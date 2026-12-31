#pragma once
#include <io/xiaohua/domain/signals.hpp>

namespace io::xiaohua::domain::field::party {
void prepare(const Json& state, Json& run, const Json& rules, bool include_team);
void switch_member(Json& run, std::int32_t id, std::int64_t now);
bool substitute(Json& run, std::int64_t now);
std::int64_t absorb(Json& run, std::int64_t damage, std::int64_t tick);
bool pulse(Json& run, std::int64_t now, Signals& signals);
} // namespace io::xiaohua::domain::field::party
