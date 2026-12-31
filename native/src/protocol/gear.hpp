#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 12> gear_requests = {
    "WeaponPromoteReq", "ReliquaryPromoteReq", "WeaponAwakenReq", "ReliquaryUpgradeReq",
    "ReliquaryDecomposeReq", "_SetReliquaryStarStateReq", "SaveAvatarReliquaryFilterReq",
    "SaveReliquaryWearCustomDataReq", "DeleteReliquaryWearCustomDataReq", "CalcWeaponUpgradeReturnItemsReq",
    "GetAvatarReliquaryFilterReq", "GetReliquaryWearCustomDataReq"
};

Json gear_promote(Context& ctx);
Json gear_refine(Context& ctx);
Json gear_upgrade(Context& ctx);
Json gear_salvage(Context& ctx);
Json gear_star(Context& ctx);
Json gear_save_filter(Context& ctx);
Json gear_delete_filter(Context& ctx);
Json gear_quote(Context& ctx);
Json gear_filters(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
