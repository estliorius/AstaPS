#pragma once

#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
inline constexpr std::array<string_view, 10> gallery_requests{
    "_BeyondCreateHallReq", "BeyondEnterDefaultHallReq", "BeyondHallSwitchSceneTemplateReq",
    "BeyondChangeHallAvatarReq", "BeyondSaveCostumeReq", "SetBeyondProfilePictureReq",
    "_GetBeyondPlayerInfoReq", "_GetBeyondPlayerSocialInfoReq", "GetBeyondGachaInfoReq", "_BeyondDoGachaReq"
};
Json gallery_packet(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
