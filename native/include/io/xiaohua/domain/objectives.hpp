#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::objectives {
// Multi-stage objectives attach to normal world quests. Players can only
// report credits previously issued by successful server transitions.
void validate(const Json& rules);
Json catalog(const Json& rules);
bool managed(const Json& rules, const Json& state, const Json& quest);
void accept(Json& state, const Json& quest, const Json& rules, std::int64_t now);
void after(Json& state, const Signals& signals, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::objectives
