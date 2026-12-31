#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 2> growth_requests = {
    "AvatarPromotionLevelReq", "TakeAchievementGoalRewardReq"
};
Json growth_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
