#pragma once
#include "collision.hpp"
#include <io/xiaohua/domain/abilities.hpp>

namespace io::xiaohua::domain::field::tactics {
void bind(Json& run, const Json& args, std::int64_t now, bool initial);
Json command(Json& run, const Json& args);
void require_equipped(const Json& run, std::string_view name);
collision::Point heading(const Json& run);
void fire(Json& field, const collision::Point& direction);
void hit(Json& run, Json& enemy, std::int64_t damage);
bool cleared(const Json& run);
void stop(Json& run, std::string_view reason, std::int64_t now);
bool contact(Json& run, std::int64_t now);
void report(Json& field, const Json& args);
} // namespace io::xiaohua::domain::field::tactics
