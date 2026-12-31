#pragma once
#include <io/xiaohua/domain/signals.hpp>
#include <optional>

namespace io::xiaohua::domain::bargains {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Return actionable quotes. A specific ID requests an error if unavailable.
Json available(const Json& state, const Json& source, std::int64_t now,
               std::optional<std::int32_t> bargain_id = std::nullopt);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::bargains
