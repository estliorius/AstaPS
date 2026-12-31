#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::tower {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);

// A read never starts an attempt or changes the persisted cycle.
Json snapshot(const Json& state, const Json& catalog, std::int64_t now);
} // namespace io::xiaohua::domain::tower
