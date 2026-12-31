#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 4> investigation_requests = {
    "TakeInvestigationRewardReq", "TakeInvestigationTargetRewardReq", "GetInvestigationMonsterReq",
    "QueryCodexMonsterBeKilledNumReq"
};
Json investigation_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
