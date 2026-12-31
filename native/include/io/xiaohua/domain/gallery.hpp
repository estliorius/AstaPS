#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::gallery {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
// Only an explicitly approved home visit can use this projection. It contains
// numeric references to local definitions, never free text or player history.
Json exhibit(const Json& card);
} // namespace io::xiaohua::domain::gallery
