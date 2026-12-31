#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::field {
void validate(const Json& rules);
Json catalog(const Json& rules);
Json perception(const Json& state);

// Simulation time is supplied by the owning server transaction. No caller
// may assert elapsed ticks, player stats, a hit, damage or a combat outcome.
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::field
