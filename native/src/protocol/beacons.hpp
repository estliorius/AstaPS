#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> beacons_requests = {
    "CheckUgcUpdateReq", "GetUgcBriefInfoReq", "GetUgcReq", "MusicGameStartReq",
    "_MusicGameBookStartReq", "_MusicGameBookSettleReq"
};
Json beacons_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
