#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::journal {
void validate(const Json& rules);
Json catalog(const Json& rules);
// Sorted, unique trial entry points visible to this account.
Json marks(const Json& state, const Json& source, std::int64_t now);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::journal
