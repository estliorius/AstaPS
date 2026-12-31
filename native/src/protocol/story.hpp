#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> story_requests = {
    "PersonalLineAllDataReq", "UnlockPersonalLineReq", "GetQuestLackingResourceReq",
    "_AnecdoteGetDataReq", "_AnecdoteFinishReq", "QuestUpdateQuestVarReq", "ItemGivingReq"
};
Json story_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
