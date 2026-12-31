#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 3> transit_requests = {
    "SnezhnayaTrainCallReq", "SnezhnayaTrainSetDestReq", "_EnterMapLayerReq"
};
Json transit_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
