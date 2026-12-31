#pragma once
#include "handlers.hpp"
#include <io/xiaohua/domain/rooms.hpp>
#include <array>
#include <span>

namespace io::xiaohua::protocol {
namespace handlers {
inline constexpr std::array<string_view, 3> entry_requests = {
    "DungeonEntryInfoReq", "GetDailyDungeonEntryInfoReq", "GetDungeonEntryExploreConditionReq"
};
Json dungeon_entry(Context& ctx);
} // namespace handlers

struct RoomRoute {
    std::string_view request;
    std::string_view response;
    bool needs_revision;
};

std::span<const RoomRoute> room_routes();

// A room packet exclusively uses room revisions. Transform the input into
// a server action, encode the response, then commit that action exactly once.
Reply dispatch_room(const Registry& registry, domain::Players& players, domain::Rooms& rooms,
                    const RoomRoute& route, std::int32_t uid, const nlohmann::json& input,
                    std::optional<std::int64_t> revision, std::string header);
} // namespace io::xiaohua::protocol
