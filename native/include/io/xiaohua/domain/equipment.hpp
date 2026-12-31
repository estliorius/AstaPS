#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::equipment {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Return a proposed equipment section. Projection and commit use identical slot swaps.
Json loadout(const Json& state, const Json& args, const Json& rules);
// Instance IDs are local to the supplied player state.
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::equipment
