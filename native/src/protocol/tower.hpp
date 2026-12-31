#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> tower_requests = {
    "TowerAllDataReq", "TowerTeamSelectReq", "TowerEnterLevelReq", "TowerBuffSelectReq",
    "TowerSurrenderReq", "TowerGetFloorStarRewardReq"
};

Json tower_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
