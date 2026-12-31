#pragma once
#include <io/xiaohua/domain/values.hpp>
#include <array>

namespace io::xiaohua::domain::markers {
inline constexpr std::size_t limit = 150;
// The legacy database stores enum names. Protocol JSON also uses these names.
inline constexpr std::array<std::string_view, 7> point_types = {
    "MapMarkPointType_NPC", "MapMarkPointType_QUEST", "MapMarkPointType_SPECIAL",
    "MapMarkPointType_MINE", "MapMarkPointType_COLLECTION", "MapMarkPointType_MONSTER",
    "MapMarkPointType_FISH_POOL"};
inline constexpr std::array<std::string_view, 3> sources = {
    "MapMarkFromType_NOE", "MapMarkFromType_MONSTER", "MapMarkFromType_QUEST"};

Json normalized_list(const Json& marks);
bool apply(Json& state, std::string_view action, const Json& args);
}
