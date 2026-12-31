#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> presets_requests = {
    "GetReliquarySetSchemeReq", "SaveReliquarySetSchemeReq", "SetReliquaryDefaultSchemeReq",
    "GetReliquaryLockGeneralOptionReq", "SetReliquaryLockGeneralOptionReq", "ReliquaryFilterStateSaveNotify"
};
Json presets_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
