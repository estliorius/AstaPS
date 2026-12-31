#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 3> perception_requests{
    "EntityAiSyncNotify", "EvtAiSyncCombatThreatInfoNotify", "EvtAiSyncSkillCdNotify"
};
Json perception_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
