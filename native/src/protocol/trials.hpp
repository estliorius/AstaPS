#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 3> trials_requests = {
    "EnterTrialAvatarActivityDungeonReq", "ReceivedTrialAvatarActivityRewardReq", "GetAllSceneGalleryInfoReq"
};
Json trials_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
