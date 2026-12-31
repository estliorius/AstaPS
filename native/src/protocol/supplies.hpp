#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 9> supplies_requests = {
    "PlayerCookArgsReq", "PlayerCookReq", "GetWidgetSlotReq", "_GetWidgetQuickSlotListReq",
    "_SetWidgetQuickSlotListReq", "SetWidgetSlotReq", "SetUpLunchBoxWidgetReq", "QuickUseWidgetReq", "WidgetDoBagReq"
};
Json supplies_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
