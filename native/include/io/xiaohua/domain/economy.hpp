#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::economy {
inline constexpr std::size_t max_mail = 500;
std::int64_t period(std::int64_t now, std::string_view refresh);
void validate(const Json& rules);
Json catalog(const Json& rules);
// A false result means the action belongs to another subsystem.
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
// Check a server-defined bundle against the configured limits without building a bag.
void validate_bundle(const Json& items, const Json& rules, bool allow_empty = false);
// Consumption must still work if the operator reduced a capacity limit.
void consume(Json& state, const Json& cost);
void grant(Json& state, const Json& items, const Json& rules);
} // namespace io::xiaohua::domain::economy
