#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::profile {
bool apply(Json& state, std::string_view action, const Json& args, bool admin);
// Only non-sensitive, explicitly selected numeric IDs leave the player record.
Json showcase(const Json& selection);
Json unlocked(const Json& profile, std::string_view type);
} // namespace io::xiaohua::domain::profile
