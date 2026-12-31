#include "node.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <iostream>
#include <thread>

namespace io::xiaohua::server {
using namespace std::chrono_literals;
using runtime::Order;
using transport::Listener;
using storage::Repository;

Node::Node(Settings settings) : options_(std::move(settings)), ticks_(options_.tick) {}

bool Node::healthy_listeners() const {
    return (!dispatch_ || dispatch_->running()) && (!game_ || game_->running()) && (!local_ || local_->running());
}

void Node::monitor() {
    db_down_ = !db_->healthy();
    if (db_down_) throw std::runtime_error("database check failed");
    if (options_.check_interval > 0s) {
        timers_.every(options_.check_interval, [this] { db_down_ = !db_->available(); });
    }
    if (rooms_) timers_.every(1min, [this] { rooms_->purge(); });
    if (connections_) timers_.every(1min, [this] { connections_->purge(); });
    timers_.every(5min, [this] { db_->purge_expired(); });
    if (options_.restart_interval > 0h) {
        timers_.after(options_.restart_interval, [this] {
            restart_ = true;
            life_.request_stop();
        });
    }
}

int Node::serve(const std::function<bool()>& interrupted) {
    // Validate the exact document we will use before opening or mutating a database.
    domain::Rules rules(load_rules(options_));
    if (!transport::valid_tls(options_.dispatch)) throw domain::Error("TLS_CONFIGURATION_INVALID");
    std::vector<runtime::Step> steps;
    steps.push_back({"DATABASE", [this] { db_ = std::make_unique<Repository>(options_.database); },
                     {{Order::storage, [this] { db_.reset(); }}}});
    steps.push_back({"SERVICES", [this] { db_->purge_expired(); }});
    if (options_.has_game()) {
        steps.push_back({"GAME_DATA", [this, &rules] {
            social_ = std::make_unique<social::Service>(options_.database);
            players_ = std::make_unique<domain::Players>(*db_, std::move(rules));
            registry_ = std::make_unique<protocol::Registry>();
            rooms_ = std::make_unique<domain::Rooms>(*players_);
            connections_ = std::make_unique<protocol::Connections>(options_.discovery,
                [db = db_.get()](protocol::Access session) {
                    const auto account = db->validate(session.token);
                    return account && account->uid == session.uid && account->id == session.account;
                });
            packets_ = std::make_unique<protocol::Dispatcher>(*registry_, *players_, social_.get(), connections_.get(), rooms_.get());
        }, {{Order::services, [this] {
            packets_.reset();
            connections_.reset();
            rooms_.reset();
            players_.reset();
            registry_.reset();
            social_.reset(); }}}});
    }
    steps.push_back({"SERVER_INSTANCES", [this] {
        auto listener = [this](const transport::Endpoint& endpoint, Role role) {
            return std::make_unique<Listener>(endpoint, [this, role](const auto& req, auto& res) {
                route(role, req, res);
            });
        };
        if (options_.has_dispatch()) dispatch_ = listener(options_.dispatch, Role::dispatch);
        if (options_.has_game()) game_ = listener(options_.game, Role::game);
        if (game_ && options_.local_kcp) {
            local_ = std::make_unique<kcp::LocalServer>(options_.game.port,
                [this](const auto& request) { return local_request(request); });
        }
    }, {{Order::ingress, [this] {
        // Both instances stay alive until all workers have left the route callbacks.
        if (local_) local_->stop();
        if (game_) game_->stop();
        if (dispatch_) dispatch_->stop();
    }}}});
    if (options_.has_dispatch()) {
        steps.push_back({"HTTP_LISTENERS", [this] { dispatch_->start(); }});
    }
    if (options_.has_game()) {
        steps.push_back({"GAME_LISTENER", [this] { game_->start(); if (local_) local_->start(); }});
    }
    steps.push_back({"MONITORS", [this] { monitor(); }, {{Order::monitors, [this] { timers_.close(); }}}});

    for (auto& step : steps) {
        step.start = [this, &interrupted, start = std::move(step.start)] {
            if (!interrupted()) start();
            if (interrupted()) life_.request_stop();
        };
    }
    try {
        if (!life_.start(std::move(steps))) return 0;
        std::clog << "Server ready (" << configuration::mode_name(options_.mode) << ")";
        if (dispatch_) std::clog << " dispatch=" << options_.dispatch.port;
        if (game_) std::clog << " game=" << options_.game.port;
        if (local_) std::clog << " local-kcp=" << options_.game.port;
        std::clog << std::endl;
        auto next_tick = Clock::now();
        bool failed = false;
        while (!interrupted() && !life_.stop_requested()) {
            const auto now = Clock::now();
            if (!healthy_listeners()) {
                failed = true;
                break;
            }
            timers_.run_due(now);
            if (now >= next_tick) {
                ticks_.record(now);
                next_tick += ((now - next_tick) / options_.tick + 1) * options_.tick;
            }
            std::this_thread::sleep_until(std::min(next_tick, now + 50ms));
        }
        life_.request_stop();
        life_.stop();
        if (failed) {
            std::cerr << "Listener stopped unexpectedly\n";
            return 1;
        }
        std::clog << "Server shutdown complete\n";
        return restart_ ? 75 : 0;
    } catch (const std::exception&) {
        const auto snapshot = life_.snapshot();
        std::cerr << "Server failed during " << (snapshot.step.empty() ? "shutdown" : snapshot.step)
                  << ". Check the configuration, data directory and listener ports.\n";
        return 1;
    }
}

int run(Settings options, const std::function<bool()>& interrupted) {
    return Node(std::move(options)).serve(interrupted);
}
} // namespace io::xiaohua::server
