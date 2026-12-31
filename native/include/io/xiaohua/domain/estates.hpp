#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::estates {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
// Call on the staged player after the corresponding home/scene action.
// The caller commits both changes or discards both on failure.
void after(Json& state, std::string_view action, const Json& rules, std::int64_t now);
} // namespace io::xiaohua::domain::estates
