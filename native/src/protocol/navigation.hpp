#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> navigation_requests = {
    "ChangeGameTimeReq", "ClientSetGameTimeReq", "ClientLockGameTimeNotify", "QueryPathReq", "ToTheMoonQueryPathReq",
    "PathfindingEnterSceneReq", "ToTheMoonEnterSceneReq"
};

Json change_game_time(Context& ctx);
Json set_game_time(Context& ctx);
Json lock_game_time(Context& ctx);
Json query_path(Context& ctx);
Json navigation_ready(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
