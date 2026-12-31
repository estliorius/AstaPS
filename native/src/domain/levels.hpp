#pragma once

#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::domain::levels {
inline constexpr std::int64_t max_level = 255;

inline std::int64_t check_curve(const Json& curve) {
    if (!curve.is_array() || curve.empty() || curve.size() >= max_level) throw Error("INVALID_EXP_CURVE");
    for (const auto& step : curve) positive(step);
    return static_cast<std::int64_t>(curve.size()) + 1;
}

// exp[L-1] is the incremental price of L -> L+1. Keep surplus even when
// stopped at a promotion gate. An expansion can use the saved balance too.
inline void advance(Json& record, const Json& curve, std::int64_t level, std::int64_t cap, std::int64_t earned) {
    auto balance = earned + (record.contains("exp") ? number(record.at("exp")) : 0);
    while (level < cap) {
        const auto price = positive(curve.at(level - 1));
        if (balance < price) break;
        balance -= price;
        ++level;
    }
    if (balance > INT32_MAX) throw Error("EXP_OVERFLOW");
    record["level"] = level;
    record["exp"] = balance;
}

inline Json& owned(Json& state, const Json& args) {
    const auto id = std::to_string(positive(args.at("avatarId")));
    const auto& avatars = rule_data::section(rule_data::section(state, "world"), "avatars");
    if (!avatars.contains(id)) throw Error("AVATAR_NOT_OWNED");
    if (!avatars.at(id).is_object()) throw Error("INVALID_AVATAR");
    return state.at("world").at("avatars").at(id);
}

} // namespace io::xiaohua::domain::levels
