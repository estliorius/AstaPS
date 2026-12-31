#pragma once

#include <io/xiaohua/domain/combat.hpp>

namespace io::xiaohua::domain::raid {
// A mechanic pauses only the next turn, never the room expiration clock.
// Definitions are frozen by the room service before any answer is accepted.
void validate(const Json& definition, const Json& encounters);
void check(const Json& room);
void begin(Json& room, std::int64_t now);
void open(Json& room, std::int64_t now);
void submit(Json& room, std::int32_t uid, std::string_view action, const Json& args, std::int64_t now);
combat::Tempo tempo(const Json& room);
void tick(Json& room);
bool perfect(const Json& room);
} // namespace io::xiaohua::domain::raid
