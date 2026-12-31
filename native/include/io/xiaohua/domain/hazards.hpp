#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::hazards {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool active(const Json& state);
void before(const Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now);
void after(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::hazards
