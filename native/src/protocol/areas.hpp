#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 15> area_requests = {
    "GetSceneAreaReq", "GetMapAreaReq", "GetAreaExplorePointReq", "_GetMultiAreaExplorePercentReq",
    "GetSceneNpcPositionReq", "EnterWorldAreaReq", "GadgetInteractReq", "NpcTalkReq", "SceneEntityMoveReq",
    "UnlockTransPointReq", "SelectWorktopOptionReq", "_ExecuteGroupInterActionReq",
    "EnterTransPointRegionNotify", "QuestTransmitReq", "GetRegionSearchReq"
};

Json scene_area(Context& ctx);
Json map_areas(Context& ctx);
Json area_exploration(Context& ctx);
Json npc_positions(Context& ctx);
Json enter_area(Context& ctx);
Json gadget_interact(Context& ctx);
Json npc_talk(Context& ctx);
Json move_self(Context& ctx);
Json discover_waypoint(Context& ctx);
Json select_worktop(Context& ctx);
Json group_interaction(Context& ctx);
Json enter_waypoint_region(Context& ctx);
Json quest_transmit(Context& ctx);
Json region_search(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
