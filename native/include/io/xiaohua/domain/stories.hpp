#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::stories {

void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin);

// Call once per successful action with all signals emitted in its transaction.
void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now);

} // namespace io::xiaohua::domain::stories
