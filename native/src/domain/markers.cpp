#include <io/xiaohua/domain/markers.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

namespace io::xiaohua::domain::markers {
namespace {
Json normalize(const Json& value) {
    if (!value.is_object() || !value.contains("sceneId") || !value.contains("position")) throw Error("INVALID_MARK");
    for (const auto& [key, ignored] : value.items()) {
        if (key != "sceneId" && key != "layerId" && key != "position" && key != "name" && key != "type" &&
            key != "source" && key != "questId" && key != "monsterId") throw Error("INVALID_MARK");
    }
    const auto& coordinates = value.at("position");
    if (!coordinates.is_array() || coordinates.size() != 3) throw Error("INVALID_POSITION");
    auto position = Json::array();
    for (const auto& item : coordinates) {
        if (!item.is_number()) throw Error("INVALID_POSITION");
        const auto coordinate = item.get<double>();
        if (!std::isfinite(coordinate) || std::abs(coordinate) > 1'000'000) throw Error("INVALID_POSITION");
        // Round exactly once to the vector format used by our wire protocol.
        position.push_back(static_cast<float>(coordinate));
    }
    return {{"sceneId", positive(value.at("sceneId"))}, {"position", std::move(position)},
            {"layerId", number(value.value("layerId", Json(0)))},
            {"name", text(value.value("name", Json("")), 64, true)},
            {"type", number(value.value("type", Json(0)), 0, 6)},
            {"source", number(value.value("source", Json(0)), 0, 2)},
            {"questId", number(value.value("questId", Json(0)))},
            {"monsterId", number(value.value("monsterId", Json(0)))}};
}

// Match the reference server's (scene, layer, truncated X, truncated Z)
// identity. A label describes a point and can never authorize movement.
auto key(const Json& mark) {
    const auto& pos = mark.at("position");
    return std::tuple{positive(mark.at("sceneId")), number(mark.at("layerId")),
                      static_cast<int>(pos.at(0).get<double>()), static_cast<int>(pos.at(2).get<double>())};
}
} // namespace

Json normalized_list(const Json& marks) {
    if (!marks.is_array() || marks.size() > limit) throw Error("INVALID_MAP");
    std::set<decltype(key(marks))> seen;
    auto list = Json::array();
    for (const auto& raw : marks) {
        auto mark = normalize(raw);
        if (!seen.insert(key(mark)).second) throw Error("MARK_EXISTS");
        list.push_back(std::move(mark));
    }
    return list;
}

bool apply(Json& state, std::string_view action, const Json& args) {
    const bool add = action == "map.add";
    const bool move = action == "map.move";
    if (!add && !move && action != "map.remove") return false;
    if (!args.is_object() || args.size() != (move ? 2u : 1u) || !args.contains("mark") ||
        (move && !args.contains("from"))) throw Error("INVALID_PARAMETERS");
    auto mark = normalize(args.at("mark"));
    auto list = state.value("markers", Json::array());
    if (!list.is_array() || list.size() > limit) throw Error("INVALID_MAP");
    const auto target = key(mark);
    const auto source = move ? key(normalize(args.at("from"))) : target;
    auto found = list.end();
    for (auto it = list.begin(); it != list.end(); ++it) {
        const auto current = key(normalize(*it));
        if (current == target && (add || source != target)) throw Error("MARK_EXISTS");
        if (current != source) continue;
        if (found != list.end()) throw Error("INVALID_MAP");
        found = it;
    }
    if (add) {
        if (list.size() >= limit) throw Error("MAP_FULL");
        list.push_back(std::move(mark));
    } else {
        if (found == list.end()) throw Error("MARK_NOT_FOUND");
        if (move) *found = std::move(mark);
        else list.erase(found);
    }
    state["markers"] = std::move(list);
    return true;
}
} // namespace io::xiaohua::domain::markers
