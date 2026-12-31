#pragma once
#include <io/xiaohua/domain/signals.hpp>
#include <optional>

namespace io::xiaohua::domain::devices {
void validate(const Json& rules);
Json catalog(const Json& rules);
Json visible(const Json& state, const Json& source, std::int64_t now);
// Supply either rules for scene actions or a public catalog for path queries.
// No copy is made unless this player's current scene has a live roadblock.
std::optional<Json> overlay(const Json& state, const Json& source, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);
} // namespace io::xiaohua::domain::devices
