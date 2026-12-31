#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::quantities {
// The same bounds apply to live recipes and persisted per-unit snapshots.
// No current stack or slot limit is applied to already purchased inputs.
inline Json total(const Json& units, std::int64_t count) {
    if (count < 0 || count > INT32_MAX) throw Error("OUT_OF_RANGE");
    if (!units.is_object() || units.size() > 128) throw Error("INVALID_ITEMS");
    Json result = Json::object();
    for (const auto& [id, amount] : units.items()) {
        identifier(id);
        const auto quantity = count * positive(amount);
        if (quantity > INT32_MAX) throw Error("STACK_LIMIT");
        result[id] = quantity;
    }
    return result;
}

} // namespace io::xiaohua::domain::quantities
