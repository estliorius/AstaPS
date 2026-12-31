#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 2> resonance_requests = {
    "AvatarChangeElementTypeReq", "MassiveEntityElementOpBatchNotify"
};
Json resonance_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
