#include "responses.hpp"
#include <sstream>

namespace io::xiaohua::server {
namespace {
Json pool_json(std::string_view name, const runtime::PoolSnapshot& pool) {
    return {{"name", name}, {"type", "BOUNDED"}, {"activeThreads", pool.active}, {"poolSize", pool.workers},
            {"maxThreads", pool.workers}, {"queuedTasks", pool.queued}, {"queueCapacity", pool.capacity},
            {"completedTasks", pool.completed}, {"failedTasks", pool.failed}, {"rejectedTasks", pool.rejected},
            {"peakQueue", pool.high_water}, {"averageMicros", pool.average_us}, {"maxWaitMicros", pool.max_wait_us}};
}

void pool_metrics(std::ostream& stream, std::string_view name, const runtime::PoolSnapshot& pool) {
    auto entry = [&](const char* metric, auto n) {
        stream << "astaps_thread_pool_" << metric << "{pool=\"" << name << "\"} " << n << '\n';
    };
    entry("active", pool.active);
    entry("workers", pool.workers);
    entry("queued", pool.queued);
    entry("capacity", pool.capacity);
    entry("high_water", pool.high_water);
    entry("completed_total", pool.completed);
    entry("rejected_total", pool.rejected);
    entry("failed_total", pool.failed);
}
} // namespace

std::string_view Node::readiness() const {
    if (!life_.ready()) return runtime::phase_name(life_.snapshot().phase);
    if (db_down_) return "DATABASE_DOWN";
    if (!healthy_listeners()) return "GAME_UNAVAILABLE";
    if (game_) {
        const auto tick = ticks_.snapshot();
        if (tick.stalled) return "GAME_TICK_STALLED";
        if (!tick.completed) return "WAITING_FOR_TICK";
    }
    return "READY";
}

Json Node::status() const {
    auto snapshot = life_.snapshot();
    const auto tick = ticks_.snapshot();
    auto stages = Json::array();
    std::int64_t elapsed = 0;
    for (const auto& entry : snapshot.timings) {
        stages.push_back({{"step", entry.step}, {"millis", entry.millis}});
        elapsed += entry.millis;
    }
    auto pools = Json::array();
    if (dispatch_) pools.push_back(pool_json("dispatch", dispatch_->snapshot()));
    if (game_) pools.push_back(pool_json("game", game_->snapshot()));
    auto ready = readiness();
    return {
        {"retcode", 0}, {"health", ready == "READY" ? "NORMAL" : "DANGER"}, {"diagnosisCode", ready},
        {"lifecycle", {{"phase", runtime::phase_name(snapshot.phase)}, {"currentStage", snapshot.step},
                       {"completedStages", std::move(stages)}, {"startupMillis", elapsed}}},
        {"threadPools", std::move(pools)},
        {"game", {{"players", db_down_ ? 0 : db_->active_sessions()}, {"maxPlayers", options_.max_players},
                  {"gameVersion", "7.3.0"}, {"uptimeMillis", tick.uptime_ms},
                  {"tick", {{"completedCount", tick.completed}, {"ageMillis", tick.age_ms},
                            {"averageMicros", tick.average_us}, {"overruns", tick.overruns}}}}},
        {"native", {{"package", "io.xiaohua.astaps"}, {"mode", configuration::mode_name(options_.mode)},
                    {"packets", counters_.packets.load()}, {"requests", counters_.requests.load()},
                    {"failedRequests", counters_.errors.load()}, {"schedulerPending", timers_.snapshot().pending},
                    {"databaseDown", db_down_.load()}}}
    };
}

std::string Node::metrics() const {
    const auto tick = ticks_.snapshot();
    std::ostringstream out;
    out << "# TYPE astaps_ready gauge\nastaps_ready " << (readiness() == "READY")
        << "\n# TYPE astaps_process_uptime_seconds gauge\nastaps_process_uptime_seconds " << tick.uptime_ms / 1000.0
        << "\nastaps_database_down " << db_down_.load()
        << "\nastaps_sessions " << (db_down_ ? 0 : db_->active_sessions())
        << "\nastaps_http_requests_total " << counters_.requests.load()
        << "\nastaps_http_errors_total " << counters_.errors.load()
        << "\nastaps_logins_total " << counters_.logins.load()
        << "\nastaps_login_rejections_total " << counters_.rejected_logins.load()
        << "\nastaps_packets_total " << counters_.packets.load()
        << "\nastaps_player_mutations_total " << counters_.mutations.load()
        << "\nastaps_scheduler_failures_total " << timers_.snapshot().failed << '\n';
    if (dispatch_) pool_metrics(out, "dispatch", dispatch_->snapshot());
    if (game_) {
        pool_metrics(out, "game", game_->snapshot());
        out << "astaps_game_ticks_total " << tick.completed
            << "\nastaps_tick_overruns_total " << tick.overruns
            << "\nastaps_tick_age_seconds " << tick.age_ms / 1000.0 << '\n';
    }
    return out.str();
}

bool Node::monitoring_route(const Request& request, Response& response) const {
    if (request.method != "GET" && request.method != "HEAD") return false;
    if (request.path == "/health/live" || request.path == "/health/ready") {
        const auto reason = request.path == "/health/ready" ? readiness() :
            (life_.live() ? "LIVE" : runtime::phase_name(life_.snapshot().phase));
        const bool up = reason == "LIVE" || reason == "READY";
        respond(response, {{"status", up ? "UP" : "DOWN"}, {"reason", reason}}, up ? 200 : 503);
    } else if (request.path == "/metrics") {
        if (!options_.metrics || !transport::local_metrics_request(request)) {
            response.status = 403;
            response.set_content("Forbidden\n", "text/plain");
        } else {
            response.status = 200;
            response.set_content(metrics(), "text/plain; version=0.0.4; charset=utf-8");
        }
    } else if (request.path == "/api/status") {
        respond(response, status());
    } else if (request.path == "/status/server") {
        respond(response, {{"retcode", 0}, {"status", {{"playerCount", db_down_ ? 0 : db_->active_sessions()},
                                                        {"maxPlayer", options_.max_players}, {"version", "7.3.0"}}}});
    } else {
        return false;
    }
    return true;
}
} // namespace io::xiaohua::server
