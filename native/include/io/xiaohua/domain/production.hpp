#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::production {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Both projections and settlement use the same clock and frozen order terms.
Json orders(const Json& state, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::production
