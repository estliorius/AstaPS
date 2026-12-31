#pragma once
#include "play_commands.hpp"

namespace io::xiaohua::client::detail {
class RoomConsole {
public:
    void execute(const commands::Command& cmd, const RoomRequest& send, std::uint32_t uid,
                 nlohmann::json& event, bool& personal_stale);
    void resume(const RoomReply& reply, std::uint32_t uid, nlohmann::json& event, bool& personal_stale);
    bool stale() const { return stale_; }

private:
    void accept(nlohmann::json next, nlohmann::json& event, bool& personal_stale);
    // Only the viewer's last validated page is eligible for new commands.
    nlohmann::json page_;
    bool stale_ = false;
};
} // namespace io::xiaohua::client::detail
