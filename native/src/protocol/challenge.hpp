#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 9> challenge_requests = {
    "LeyLineChallengeGetDataReq", "LeyLineChallengeGetAvatarListReq", "LeyLineChallengeSetTeamReq",
    "LeyLineChallengeEnterReq", "LeyLineChallengeSetRoundTeamReq", "LeyLineChallengeStartReq",
    "LeyLineChallengeRetryReq", "LeyLineChallengeTerminateReq", "LeyLineChallengeTakeRewardReq"
};
Json challenge_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
