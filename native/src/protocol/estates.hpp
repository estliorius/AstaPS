#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 7> estates_requests = {
    "HomeChooseModuleReq", "HomeChangeModuleReq", "HomeModuleSeenReq", "HomeSaveArrangementNoChangeReq",
    "HomeSceneInitFinishReq", "HomeTransferReq", "HomeSceneJumpReq"
};
Json estates_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
