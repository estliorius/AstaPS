#pragma once

#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::dungeons {

void validate(const Json& rules);
Json catalog(const Json& rules);
void eligible(const Json& state, std::int32_t dungeon, const Json& definition, std::int64_t now);
// Only the room service can call this transition, using the frozen definition
// and a successful, server-simulated terminal turn. It is not a player action.
void settle(Json& state, std::int32_t dungeon, const Json& definition, std::int64_t room_id,
            std::int64_t attempt, std::int32_t turns, const Json& rules, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules);

} // namespace io::xiaohua::domain::dungeons
