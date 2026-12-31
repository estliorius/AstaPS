#pragma once
#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 6> objectives_requests{
    "AddQuestContentProgressReq", "_AddQuestContentProgressBatchReq", "WatcherEventNotify",
    "WatcherEventStageNotify", "WatcherEventTypeNotify", "CancelCoopTaskReq"
};
Json objectives_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
