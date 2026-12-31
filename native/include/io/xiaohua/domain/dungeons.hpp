#pragma once

#include <io/xiaohua/domain/signals.hpp>
#include <optional>

namespace io::xiaohua::domain::dungeons {

void validate(const Json& rules);
Json catalog(const Json& rules);
void eligible(const Json& state, std::int32_t dungeon, const Json& definition, std::int64_t now);
// Only the room service can call this transition, using the frozen definition
// and a successful, server-simulated terminal turn. It is not a player action.
void settle(Json& state, std::int32_t dungeon, const Json& definition, std::int64_t room_id,
            std::int64_t attempt, std::int32_t turns, const Json& rules, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules);

// Internal room transitions. The caller owns the room revision and has already
// checked membership. The authored route is frozen before the first turn.
void prepare_run(Json& room, const Json& catalog);
bool advance_stage(Json& room, std::int64_t now);
void rescue_window(Json& room, std::int64_t now);
void checkpoint(Json& room, std::int32_t uid, std::string_view action, const Json& args, std::int64_t now);
void cooperate(Json& room, std::int32_t uid, std::string_view action, const Json& args, std::int64_t now);
void record_turn(Json& room, std::int32_t actor, bool skipped);
std::optional<Json> coop_reward(const Json& room, std::int32_t uid);
void reset_run(Json& room);

} // namespace io::xiaohua::domain::dungeons
