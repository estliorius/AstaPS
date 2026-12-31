#include <io/xiaohua/domain/resonance.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include "collision.hpp"

namespace io::xiaohua::domain::resonance {
namespace {
using rule_data::section;
using rule_data::fields;
using collision::point;
constexpr std::int64_t last_second = 253402300799;
} // namespace

void validate(const Json& rules) {
    const auto& stations = section(rules, "resonance");
    if (stations.size() > 128) throw Error("TOO_MANY_STATIONS");
    for (const auto& [id, station] : stations.items()) {
        identifier(id);
        fields(station, {"name", "school", "sceneId", "position", "range"});
        text(station.at("name"), 48);
        const auto& school = station.at("school");
        if (school != "ember" && school != "frost" && school != "stone") throw Error("UNKNOWN_SCHOOL");
        const auto& scene = section(section(rules, "scenes"), std::to_string(positive(station.at("sceneId"))));
        if (scene.empty()) throw Error("UNKNOWN_SCENE");
        const auto& position = station.at("position");
        if (collision::distance_squared(point(position), point(scene.at("spawn"))) >
            collision::square(positive(scene.at("radius")))) throw Error("OUTSIDE_SCENE");
        collision::Obstacles(scene).require_free(position);
        number(station.at("range"), 1, 8);
    }
}

Json catalog(const Json& rules) { return section(rules, "resonance"); }

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/) {
    if (action != "resonance.attune") return false;
    fields(args, {"sceneId", "areaId"});
    const auto area = positive(args.at("areaId"));
    const auto index = std::to_string(area);
    const auto scene_id = positive(args.at("sceneId"));
    const auto& spec = section(section(rules, "resonance"), index);
    if (spec.empty()) throw Error("UNKNOWN_STATION");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    const auto& scene = section(state, "scene");
    if (spec.at("sceneId") != scene_id || scene.value("sceneId", Json(0)) != scene_id) throw Error("WRONG_SCENE");
    const auto& world = section(state, "world");
    if (!world.contains("activeAvatarId")) throw Error("EMPTY_ROSTER");
    const auto key = std::to_string(positive(world.at("activeAvatarId")));
    if (!section(world, "avatars").contains(key)) throw Error("UNKNOWN_AVATAR");
    const auto& map = section(rules, "scenes").at(std::to_string(scene_id));
    const auto here = point(scene.at("position")), there = point(spec.at("position"));
    if (collision::distance_squared(here, there) > collision::square(positive(spec.at("range"))))
        throw Error("ENTITY_TOO_FAR");
    if (collision::Obstacles(map).blocked(here, there)) throw Error("SCENE_OBSTRUCTED");
    const auto& bindings = section(section(state, "resonance"), "attuned");
    if (!bindings.contains(key) && bindings.size() >= 512) throw Error("HISTORY_FULL");
    const auto& existing = section(bindings, key);
    if (now < number(scene.at("lastAt"), 0, last_second) || now > last_second ||
        now < number(existing.value("attunedAt", Json(0)), 0, last_second)) throw Error("CLOCK_ROLLBACK");
    if (existing.contains("areaId") && existing.at("areaId") == area && existing.at("school") == spec.at("school"))
        throw Error("RESONANCE_UNCHANGED");
    state["resonance"]["attuned"][key] = {{"areaId", area}, {"school", spec.at("school")}, {"attunedAt", now}};
    return true;
}
} // namespace io::xiaohua::domain::resonance
