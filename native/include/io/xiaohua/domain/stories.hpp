#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::stories {

void validate(const Json& rules);
Json catalog(const Json& rules);
// Read-only projections use the same gates as starting and delivering a story.
Json missing_prerequisites(const Json& state, const Json& script);
bool in_region(const Json& state, const Json& rules, std::int32_t region);
const Json& current_stage(const Json& record);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin);

// Call once per successful action with all signals emitted in its transaction.
void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now);

} // namespace io::xiaohua::domain::stories
