#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 9> field_requests = {
    "EntityForceSyncReq", "EvtDoSkillSuccNotify", "EvtAvatarEnterFocusNotify",
    "EvtAvatarUpdateFocusNotify", "EvtAvatarExitFocusNotify", "EvtSetAttackTargetNotify",
    "SeeMonsterReq", "MonsterAlertChangeNotify", "CombatInvocationsNotify"
};

Json field_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
