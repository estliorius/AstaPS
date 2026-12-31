#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::navigation {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);

// Each corner is an integer target for one ordinary scene.move. No state changes.
Json path(const Json& state, const Json& catalog, std::int32_t scene_id, const Json& destination);
} // namespace io::xiaohua::domain::navigation
