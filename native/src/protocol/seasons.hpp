#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> season_requests = {
    "GetActivityInfoReq", "ActivityTakeWatcherRewardReq", "SetBattlePassViewedReq",
    "TakeBattlePassMissionPointReq", "TakeBattlePassRewardReq", "_BattlePassSetRewardPlanReq",
    "_TakeDailyTaskScoreRewardReq"
};

Json season_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
