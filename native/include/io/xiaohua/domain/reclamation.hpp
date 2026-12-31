#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::reclamation {
void validate(const Json& rules);
Json catalog(const Json& rules);
Json recommend(const Json& state, const Json& source, std::int32_t avatar_id);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
// Apply within the same player transaction as legacy salvage actions.
void after(Json& state, std::string_view action, const Json& rules, std::int64_t now, const Json& args = Json::object());
} // namespace io::xiaohua::domain::reclamation
