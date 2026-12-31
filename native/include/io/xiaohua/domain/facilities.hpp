#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::facilities {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
bool occupied(const Json& state);
void after(Json& state, std::string_view action, const Signals& signals);
std::int64_t wood_used(const Json& state, const std::string& key, std::int64_t now);
} // namespace io::xiaohua::domain::facilities
