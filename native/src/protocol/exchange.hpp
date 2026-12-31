#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 4> exchange_requests = {
    "BuyResinReq", "GetActivityShopSheetInfoReq", "GetShopmallDataReq", "ReunionBriefInfoReq"
};
Json exchange_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
