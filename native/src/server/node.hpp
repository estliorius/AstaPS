#pragma once

#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/domain/rooms.hpp>
#include <io/xiaohua/kcp/local.hpp>
#include <io/xiaohua/social/service.hpp>
#include <io/xiaohua/server/application.hpp>

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace io::xiaohua::server {
using Clock = runtime::Clock;
using Json = nlohmann::json;
using Request = httplib::Request;
using Response = httplib::Response;

struct Counters {
    std::atomic<std::uint64_t> requests{}, errors{}, rejected_logins{}, logins{}, packets{}, mutations{};
};

// A bounded token bucket for expensive password operations, keyed by the TCP
// peer. No client-supplied proxy header is a source of identity.
class Admission {
public:
    bool accept(const std::string& peer, Clock::time_point now = Clock::now());
private:
    struct Bucket {
        Clock::time_point updated;
        double credit;
    };
    std::mutex mutex_;
    std::unordered_map<std::string, Bucket> buckets_;
};

enum class Role { dispatch, game };

class Node {
public:
    explicit Node(Settings settings);
    int serve(const std::function<bool()>& interrupted);

private:
    void monitor();
    kcp::Response local_request(const kcp::Request& request);
    void route(Role listener, const Request& request, Response& response);
    void handle(Role listener, const Request& request, Response& response);
    bool account_route(const Request& request, Response& response);
    bool player_route(const Request& request, Response& response);
    bool monitoring_route(const Request& request, Response& response) const;
    std::string_view readiness() const;
    Json status() const;
    std::string metrics() const;
    bool healthy_listeners() const;
    storage::Account authenticate(const Request& request);

    Settings options_;
    Counters counters_;
    Admission admission_;
    runtime::Scheduler timers_;
    runtime::TickMonitor ticks_;
    std::atomic_bool db_down_{false};
    bool restart_ = false;
    std::unique_ptr<storage::Repository> db_;
    std::unique_ptr<domain::Players> players_;
    std::unique_ptr<protocol::Registry> registry_;
    std::unique_ptr<social::Service> social_;
    std::unique_ptr<kcp::LocalServer> local_;
    std::unique_ptr<domain::Rooms> rooms_;
    std::unique_ptr<protocol::Connections> connections_;
    std::unique_ptr<protocol::Dispatcher> packets_;
    std::unique_ptr<transport::Listener> dispatch_;
    std::unique_ptr<transport::Listener> game_;
    runtime::Lifecycle life_; // destroyed before any object referenced by cleanup hooks
};
} // namespace io::xiaohua::server
