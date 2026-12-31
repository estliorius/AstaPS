#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 4> devices_requests = {
    "EvtCreateGadgetNotify", "EvtDestroyGadgetNotify",
    "UpdateAbilityCreatedMovingPlatformNotify", "ObstacleModifyNotify"
};
Json devices_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
