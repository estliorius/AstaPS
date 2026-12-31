#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 2> advisor_requests = {"GetGameplayRecommendationReq", "WearTpsEquipReq"};
Json advisor_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
