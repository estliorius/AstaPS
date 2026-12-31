#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> scenario_requests = {
    "QuestCreateEntityReq", "QuestDestroyEntityReq", "QuestDestroyNpcReq",
    "ClientScriptEventNotify", "ExecuteGadgetLuaReq", "CutSceneFinishNotify"
};
Json scenario_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
