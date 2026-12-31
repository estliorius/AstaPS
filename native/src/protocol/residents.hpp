#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 5> residents_requests = {
    "HomeAvatarSummonEventReq", "HomeAvatarSummonFinishReq", "HomeAvatarTalkReq",
    "HomeAvatarRewardEventGetReq", "HomeResourceTakeFetterExpReq"
};
Json residents_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
