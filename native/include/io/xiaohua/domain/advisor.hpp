#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::advisor {
// Accept either validated rules or their public catalog. No recommendation is
// cached: ownership, training, stock and combat caps are evaluated together.
Json recommend(const Json& state, const Json& source, std::int32_t avatar_id);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::advisor
