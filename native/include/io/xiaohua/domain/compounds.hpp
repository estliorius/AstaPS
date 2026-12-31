#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::compounds {
void validate(const Json& rules);
bool eligible(const Json& state, const Json& recipe);
Json orders(const Json& state, std::int64_t now);
Json rewards(const Json& state, const Json& args, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now);
} // namespace io::xiaohua::domain::compounds
