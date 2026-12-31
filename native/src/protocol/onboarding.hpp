#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 3> onboarding_requests = {
    "SetPlayerBornDataReq", "_UiSettingInputTypeNotify", "PushTipsReadFinishReq"
};
Json onboarding_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
