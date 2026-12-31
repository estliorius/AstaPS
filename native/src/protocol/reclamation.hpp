#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> reclamation_requests = {
    "GetReliquaryTransferReq", "GetReliquaryOfferingReq", "GetReliquaryPurchaseReq",
    "GetReliquaryDustReq", "GetReliquaryDustSelectReq", "GetReliquaryRecommendationReq"
};
Json reclamation_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
