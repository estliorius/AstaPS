#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::expeditions {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now);
} // namespace io::xiaohua::domain::expeditions
