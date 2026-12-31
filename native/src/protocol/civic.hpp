#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 8> civic_requests = {
    "PlayerOfferingReq", "TakeOfferingLevelRewardReq", "LevelupCityReq", "GetCityReputationMapInfoReq",
    "GetCityReputationInfoReq", "TakeCityReputationLevelRewardReq", "TakeCityReputationExploreRewardReq",
    "TakeCityReputationParentQuestReq"
};
Json civic_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
