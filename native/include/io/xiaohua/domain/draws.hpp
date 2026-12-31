#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::draws {
void validate(const Json& rules);
Json catalog(const Json& rules);
Json snapshot(const Json& state, const Json& source, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::draws
