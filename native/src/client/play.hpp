#pragma once
#include <io/xiaohua/client/session.hpp>
#include <io/xiaohua/kcp/local.hpp>
#include <io/xiaohua/protocol/registry.hpp>

namespace io::xiaohua::client::detail {

struct Failure { const char* code; };
inline void require(bool condition, const char* code = "INVALID_RESPONSE") {
    if (!condition) throw Failure{code};
}

// A known rejection is safe to present and does not imply a lost response.
// Unknown outcomes terminate the session without retrying any commands.
struct Rejected { const char* code; bool conflict = false; };
[[noreturn]] void rejected(int status, std::string_view code);

using Post = std::function<kcp::Response(bool packet, std::string body, std::optional<std::int64_t> revision)>;

struct RoomReply {
    nlohmann::json data;
    std::string tag;
};
using RoomRequest = std::function<RoomReply(std::int64_t after, const nlohmann::json& command)>;

struct Restored {
    std::int64_t revision;
    RoomReply room;
    bool rebuilt;
};
using Reconnect = std::function<Restored(std::int64_t known_revision)>;

enum class ViewKind { snapshot, map, player, catalog };
using VisitRequest = std::function<nlohmann::json(std::string_view, const nlohmann::json&)>;
using AdvisorRead = std::function<kcp::Response(std::int32_t)>;
using ReadView = std::function<kcp::Response(ViewKind)>;
void project_intent(nlohmann::json& out, const nlohmann::json& enemy, const nlohmann::json& fight);
void project_lights(nlohmann::json& out, const nlohmann::json& data);
nlohmann::json map_view(std::uint32_t uid, const kcp::Response& reply, std::int64_t revision);
void project_transit(nlohmann::json& event, const nlohmann::json& state, std::string_view command,
                     const nlohmann::json& args);
nlohmann::json scene_view(const protocol::Registry& schema, std::uint32_t uid,
                          const kcp::Response& reply, std::int64_t revision);

struct Console {
    std::istream& input;
    const EventSink& emit;
    void run(const protocol::Registry& schema, std::uint32_t uid, const std::string& token, int kcp_port,
             std::int64_t revision, const Post& post, const ReadView& read_view, const AdvisorRead& advisor,
             const VisitRequest& visit,
             const RoomRequest& request_room,
             const std::function<void()>& check_connection, const Reconnect& reconnect,
             nlohmann::json& report) const;
};

} // namespace io::xiaohua::client::detail
