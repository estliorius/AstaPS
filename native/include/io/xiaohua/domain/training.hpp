#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::training {
inline constexpr std::size_t max_skills = 128;
inline constexpr std::size_t max_talents = 64;
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, bool admin);
} // namespace io::xiaohua::domain::training
