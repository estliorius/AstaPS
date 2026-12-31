#pragma once

#include <io/xiaohua/domain/values.hpp>

#include <algorithm>
#include <initializer_list>

namespace io::xiaohua::domain::rule_data {
using Keys = std::initializer_list<std::string_view>;

// Reject unknown fields even when a client happens to send a valid subset.
// Keep an absent optional rule distinct from an explicitly malformed section.
inline void fields(const Json& object, Keys required, Keys optional = {}) {
    if (!object.is_object() || object.size() > required.size() + optional.size()) throw Error("INVALID_FIELDS");
    for (auto key : required) {
        if (!object.contains(key)) throw Error("MISSING_FIELD");
    }
    for (const auto& [key, value] : object.items()) {
        if (std::find(required.begin(), required.end(), key) == required.end() &&
            std::find(optional.begin(), optional.end(), key) == optional.end()) throw Error("INVALID_FIELDS");
    }
}

inline const Json& section(const Json& root, std::string_view key) {
    static const Json empty = Json::object();
    const auto it = root.find(key);
    if (it == root.end()) return empty;
    if (!it->is_object()) throw Error("INVALID_SECTION");
    return *it;
}
} // namespace io::xiaohua::domain::rule_data
