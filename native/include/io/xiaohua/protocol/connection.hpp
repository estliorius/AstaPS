#pragma once

#include <io/xiaohua/protocol/dispatcher.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <span>

namespace io::xiaohua::protocol {

// Operates exclusively on callers already authenticated by the local server.
// A transport reconnect can resume the load sequence. A new login invalidates it.
struct Access {
    std::int32_t uid;
    std::int64_t account;
    std::string_view token;
};

struct ConnectionRoute {
    std::string_view request;
    std::string_view response;
};

std::span<const ConnectionRoute> connection_routes();

class Connections {
public:
    using Clock = std::chrono::steady_clock;
    using Json = nlohmann::json;
    // Live servers supply a read-only authority shared by dispatch and game
    // nodes. It must not re-enter Connections or retain the borrowed token.
    using CurrentSession = std::function<bool(Access)>;
    explicit Connections(Json discovery, std::size_t capacity = 4096);
    Connections(Json discovery, CurrentSession current, std::size_t capacity = 4096);
    ~Connections();
    Connections(const Connections&) = delete;
    Connections& operator=(const Connections&) = delete;

    Json begin(Access session, const Json& options, Clock::time_point now = Clock::now());
    Json web(Access session, const Json& options, Clock::time_point now = Clock::now());
    Json visibility(Access session, const Json& options, Clock::time_point now = Clock::now());
    Json online(Access session, const social::Service& social, std::int32_t after = 0,
                Clock::time_point now = Clock::now());
    void touch(Access session, Clock::time_point now = Clock::now());
    Json status(Access session, Clock::time_point now = Clock::now());
    void close(Access session);
    void purge(Clock::time_point now = Clock::now());

    // Commit a transition only after encoding its response.
    Frame answer(const Registry& schema, Access session, const ConnectionRoute& route, const Json& input,
                 std::string header, const social::Service* social = nullptr, Clock::time_point now = Clock::now());

    // Ready-only overworld map. Private script definitions are never serialized.
    Json map_snapshot(Access session, const storage::Player& player, const Json& catalog,
                      Clock::time_point now = Clock::now());

    // A fresh read-only projection of the active scene or real-time field.
    std::string scene_snapshot(const Registry& schema, Access session, const storage::Player& player,
                               const Json& catalog, Clock::time_point now = Clock::now());

    // Build all pushes from one immutable player revision. No other player's
    // data, credentials, configuration secrets or login metadata is emitted.
    std::string snapshot(const Registry& schema, Access session, const storage::Player& player,
                         const Json& catalog, Clock::time_point now = Clock::now());

private:
    Json open(Access session, const Json& options, Clock::time_point now, bool web);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace io::xiaohua::protocol
