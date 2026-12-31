#pragma once
#include <io/xiaohua/domain/values.hpp>

#include <array>

namespace io::xiaohua::domain::field {
inline constexpr std::array<std::string_view, 6> abilities{"strike", "burst", "guard", "mend", "bolt", "dash"};

inline std::string ability_name(std::int64_t id) {
    if (id < 1 || id > static_cast<std::int64_t>(abilities.size())) throw Error("UNKNOWN_FIELD_SKILL");
    return std::string(abilities[static_cast<std::size_t>(id - 1)]);
}
} // namespace io::xiaohua::domain::field
