#pragma once
#include <io/xiaohua/domain/values.hpp>
#include <set>

namespace io::xiaohua::domain::presets {
std::set<int> artifact_sets(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
} // namespace io::xiaohua::domain::presets
