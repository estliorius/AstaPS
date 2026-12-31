#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::seasons {

void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now);

// Read-only projections accept the public schedule, i.e. catalog(rules).
std::int32_t current(const Json& schedule, std::int64_t now);
Json snapshot(const Json& state, const Json& schedule, std::int32_t id, std::int64_t now);

} // namespace io::xiaohua::domain::seasons
