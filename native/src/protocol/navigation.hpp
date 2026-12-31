#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 5> navigation_requests = {
    "ChangeGameTimeReq", "ClientSetGameTimeReq", "ClientLockGameTimeNotify", "QueryPathReq", "ToTheMoonQueryPathReq"
};

Json change_game_time(Context& ctx);
Json set_game_time(Context& ctx);
Json lock_game_time(Context& ctx);
Json query_path(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
