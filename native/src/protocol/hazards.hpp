#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> hazards_requests = {
    "WorldPlayerReviveReq", "AvatarDieAnimationEndReq", "SceneEntityDrownReq",
    "PersonalSceneJumpReq", "ExitTransPointRegionNotify", "ExecuteGroupTriggerReq"
};
Json hazards_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
