#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::transit {
void validate(const Json& rules);
Json catalog(const Json& rules);
Json visible(const Json& state, const Json& source, std::int64_t now);
// Gate the original facilities entry points on any transit layer requirement.
void before(const Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::transit
