#pragma once
#include "play_commands.hpp"

namespace io::xiaohua::client::detail {
class RoomConsole {
public:
    void execute(const commands::Command& cmd, const RoomRequest& send, std::uint32_t uid,
                 nlohmann::json& event, bool& personal_stale);
    bool stale() const { return stale_; }

private:
    // Only the viewer's last validated page is eligible for new commands.
    nlohmann::json page_;
    bool stale_ = false;
};
} // namespace io::xiaohua::client::detail
