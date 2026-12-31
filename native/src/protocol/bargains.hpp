#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 3> bargains_requests = {
    "GetBargainDataReq", "GetAllActivatedBargainDataReq", "BargainOfferPriceReq"
};
Json bargains_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
