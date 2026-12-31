#pragma once
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::domain::gear {
inline constexpr std::int64_t max_rank = 16;

// Enhancement and combat share the persisted rank bounds. Zero is represented
// by an absent field so old equipment instances need no migration.
struct Ranks {
    std::int64_t promotion;
    std::int64_t refinement;
};

inline Ranks ranks(const Json& entry) {
    rule_data::fields(entry, {}, {"promotion", "refinement", "favorite"});
    if (entry.contains("favorite") && !entry.at("favorite").is_boolean()) throw Error("INVALID_GEAR_STATE");
    return {entry.contains("promotion") ? number(entry.at("promotion"), 1, max_rank) : 0,
            entry.contains("refinement") ? number(entry.at("refinement"), 1, max_rank) : 0};
}

void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin);
// Read-only projection of materials left over after one exact-price upgrade.
Json surplus(const Json& state, const Json& catalog, std::int32_t id, const Json& offered);
} // namespace io::xiaohua::domain::gear
