#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 16> housing_requests = {
    "TryEnterHomeReq", "HomeChangeEditModeReq", "HomeEnterEditModeFinishReq", "HomeUpdateArrangementInfoReq",
    "FurnitureMakeReq", "FurnitureMakeStartReq", "FurnitureMakeCancelReq", "TakeFurnitureMakeReq",
    "HomeResourceTakeHomeCoinReq", "GetHomeLevelUpRewardReq", "GetFurnitureCurModuleArrangeCountReq",
    "HomeGetArrangementInfoReq", "HomeGetBlueprintSlotInfoReq", "HomePreviewBlueprintReq",
    "HomeCreateBlueprintReq", "HomeDeleteBlueprintReq"
};

Json enter_home(Context& ctx);
Json home_edit(Context& ctx);
Json home_edit_ready(Context& ctx);
Json update_home_layout(Context& ctx);
Json furniture_list(Context& ctx);
Json furniture_start(Context& ctx);
Json furniture_cancel(Context& ctx);
Json furniture_take(Context& ctx);
Json collect_home_coin(Context& ctx);
Json home_level_reward(Context& ctx);
Json furniture_counts(Context& ctx);
Json home_layout(Context& ctx);
Json blueprint_list(Context& ctx);
Json blueprint_preview(Context& ctx);
Json blueprint_save(Context& ctx);
Json blueprint_delete(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
