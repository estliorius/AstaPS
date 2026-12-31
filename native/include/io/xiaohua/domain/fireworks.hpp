#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::fireworks {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Empty outside the matching scene, version or display window.
Json visible(const Json& state, const Json& source, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::fireworks
