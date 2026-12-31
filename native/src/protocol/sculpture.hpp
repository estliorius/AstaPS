#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 4> sculpture_requests = {
    "IceCreatureSetTypeGadgetReq", "IceCreatureBuildReq", "IceCreatureGadgetRemoveReq", "IceCreatureLikeReq"
};
Json sculpture_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
