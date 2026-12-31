#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::beacons {
inline constexpr int private_base = 900000;
void validate(const Json& rules);
Json catalog(const Json& rules);
// Local courses plus only the current player's private exercises.
Json collection(const Json& state, const Json& source);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::beacons
