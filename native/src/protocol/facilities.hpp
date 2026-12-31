#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> facilities_requests = {
    "EvtAvatarLockChairReq", "EvtAvatarSitDownNotify", "EvtAvatarStandUpNotify", "HitTreeNotify",
    "GetHomeExchangeWoodInfoReq", "CreateVehicleReq", "VehicleInteractReq"
};
Json facilities_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
