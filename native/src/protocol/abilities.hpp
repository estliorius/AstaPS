#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> abilities_requests{
    "ClientAbilityInitFinishNotify", "ClientAbilitiesInitFinishCombineNotify",
    "ClientAbilityChangeNotify", "AbilityInvocationsNotify", "EvtBulletMoveNotify",
    "EvtBulletHitNotify", "EvtBulletDeactiveNotify"
};
Json abilities_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
