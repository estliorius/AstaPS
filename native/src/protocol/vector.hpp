#pragma once
#include "handlers.hpp"
#include <cmath>

namespace io::xiaohua::protocol::handlers {
// The wire uses floats, while scene and field rules use integral coordinates.
// Reject fractional input and non-finite values before narrowing.
inline Json grid_point(const Json& vector) {
    Json result = Json::array();
    for (const auto* field : {"x", "y", "z"}) {
        const auto value = vector.value(field, Json(0));
        if (!value.is_number()) throw Error("INVALID_POSITION");
        const auto coordinate = value.get<double>();
        if (!std::isfinite(coordinate) || std::abs(coordinate) > 1'000'000 || std::trunc(coordinate) != coordinate)
            throw Error("INVALID_POSITION");
        result.push_back(static_cast<std::int64_t>(coordinate));
    }
    return result;
}
} // namespace io::xiaohua::protocol::handlers
