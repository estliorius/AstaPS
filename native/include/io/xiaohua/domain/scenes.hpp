#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::scenes {
// Resolve optional scenario bundles into ordinary stories and scene actors
// before validating cross-references and constructing the public catalogue.
Json expand_scenarios(Json rules);
void validate(const Json& rules);
Json catalog(const Json& rules);
// Visible entities at the last committed scene tick. Never run timers or scripts here.
Json visible(const Json& state, const Json& catalog);

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);

// Only pass signals produced by the authoritative combat and dungeon domains.
// Scene scripts cannot invoke this hook recursively.
void react(Json& state, const Signal& event, const Json& rules, std::int64_t now, Signals& signals);
} // namespace io::xiaohua::domain::scenes
