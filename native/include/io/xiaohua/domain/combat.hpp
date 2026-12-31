#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::combat {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Clients choose actions. Only a terminal turn can emit a combat signal.
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals);

// Co-op fights use each player's UID in the member.avatarId field. The room
// owns turn order, authorization and settlement. Pass only server-built members.
Json party_member(const Json& player, std::int32_t uid, std::int32_t avatar_id);
Json party_start(const Json& encounter, std::int32_t encounter_id, const Json& members, std::int64_t now);
// A terminal fight remains available for inspection. Returns "", "win" or "defeat".
enum class Tempo { normal, exposed, pressure };
std::string_view party_turn(Json& fight, std::int32_t uid, const Json& args, std::int64_t now,
                            Tempo tempo = Tempo::normal);
} // namespace io::xiaohua::domain::combat
