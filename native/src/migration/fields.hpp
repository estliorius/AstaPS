#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::migration::detail {
using Id = std::int32_t;
using domain::Json;

// Never propagate parser diagnostics, database messages, input paths or record values.
struct Failure { const char* code; };

inline void check(bool condition, const char* code) {
    if (!condition) throw Failure{code};
}

// Relaxed JSON integers and canonical MongoDB Extended JSON int32/int64.
// Parse directly into the Java field width. Never round via double or wrap unsigned values.
inline Id integer(const Json& value, Id minimum = 0, Id maximum = INT32_MAX) {
    if (!value.is_object()) return static_cast<Id>(domain::number(value, minimum, maximum));
    check(value.size() == 1 && (value.contains("$numberInt") || value.contains("$numberLong")) &&
          value.begin()->is_string(), "INVALID_INTEGER");
    const auto& str = value.begin()->get_ref<const std::string&>();
    Id id{};
    const auto [end, ec] = std::from_chars(str.data(), str.data() + str.size(), id);
    check(ec == std::errc{} && end == str.data() + str.size() && id >= minimum && id <= maximum &&
          str == std::to_string(id), "INVALID_INTEGER");
    return id;
}

inline Id field(const Json& row, std::string_view key, Id fallback = 0) {
    return row.contains(key) ? integer(row.at(key)) : fallback;
}

void preferences(const Json& row, Json& state);
} // namespace io::xiaohua::migration::detail
