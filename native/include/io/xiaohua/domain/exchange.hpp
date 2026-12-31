#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::exchange {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);

// Read the live sheet windows and a previously earned return mission without
// starting a visit, regenerating saved energy or extending the eligibility gap.
Json sheets(const Json& state, const Json& source, std::int64_t now, std::int32_t shop_type = 0);
Json mission(const Json& state, const Json& source, std::int64_t now);
} // namespace io::xiaohua::domain::exchange
