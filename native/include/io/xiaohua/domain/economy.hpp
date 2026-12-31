#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::economy {
std::int64_t period(std::int64_t now, std::string_view refresh);
void validate(const Json& rules);
Json catalog(const Json& rules);
// A false result means the action belongs to another subsystem.
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
void grant(Json& state, const Json& items, const Json& rules);
} // namespace io::xiaohua::domain::economy
