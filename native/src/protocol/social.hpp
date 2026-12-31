#pragma once

#include <io/xiaohua/social/service.hpp>
#include <span>

namespace io::xiaohua::protocol {

// Social transactions never read or modify a player save or its revision.
struct SocialRoute {
    std::string_view request;
    std::string_view response;
    nlohmann::json (*handler)(social::Service&, std::int32_t, const nlohmann::json&);
};

std::span<const SocialRoute> social_routes();

} // namespace io::xiaohua::protocol
