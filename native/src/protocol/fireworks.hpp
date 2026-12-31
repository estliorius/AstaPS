#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 2> fireworks_requests = {"ReformFireworksReq", "LaunchFireworksReq"};
Json fireworks_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
