#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::civic {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin);
// Read-only reputation projection. Only a successful contribution or claim
// publishes the player's definition and progress.
Json inspect(const Json& state, const Json& rules, std::int32_t city);
} // namespace io::xiaohua::domain::civic
