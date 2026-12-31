#include <io/xiaohua/domain/estates.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/housing.hpp>

#include <cstdlib>
#include <set>

namespace io::xiaohua::domain::estates {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_modules = 8, max_history = 32;

std::string key(const Json& value) { return std::to_string(positive(value)); }

const Json& module(const Json& config, const std::string& id) {
    const auto& list = config.at("modules");
    if (!list.contains(id)) throw Error("UNKNOWN_HOME_MODULE");
    return list.at(id);
}

void grid_point(const Json& point, int side) {
    if (!point.is_array() || point.size() != 3) throw Error("INVALID_POSITION");
    number(point.at(0), 0, side - 1);
    number(point.at(1), 0, 0);
    number(point.at(2), 0, side - 1);
}

void check_time(const Json& state, std::int64_t now) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    for (auto name : {"estates", "housing", "residents"})
        if (number(section(state, name).value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
}

void remember(Json& data, const char* table, const std::string& id, std::int64_t now) {
    const auto& history = section(data, table);
    if (history.contains(id)) return;
    if (history.size() >= max_history) throw Error("HOME_MODULE_LIMIT");
    data[table][id] = now;
}

Json& bind_home(Json& state, const Json& config, std::int64_t now) {
    if (!state.contains("estates")) state["estates"] = Json::object();
    auto& data = state.at("estates");
    if (!data.is_object()) throw Error("INVALID_HOME_STATE");
    // An existing courtyard remains authoritative. Never copy a home record
    // into a module, even on the first action with the feature enabled.
    if (!data.contains("moduleId")) data["moduleId"] = config.at("defaultModuleId");
    remember(data, "unlocked", key(config.at("defaultModuleId")), now);
    if (!section(data, "unlocked").contains(key(data.at("moduleId")))) throw Error("INVALID_HOME_STATE");
    data["lastAt"] = now;
    return data;
}

bool indoors(const Json& data) {
    return section(data, "location").value("target", "") == "room";
}

void check_resident(const Json& state, std::int64_t now) {
    const auto& event = section(section(state, "residents"), "active");
    if (!event.empty() && number(event.at("expiresAt"), 1, last_second) > now) throw Error("RESIDENT_EVENT_ACTIVE");
}

// Pick the nearest free square in deterministic row order. A safe arrival
// may use any free tile. Doors and furniture require an adjacent square.
Json landing(const Json& home, const Json& housing, const Json& anchor, bool safe) {
    const auto side = positive(housing.at("gridSize"));
    grid_point(anchor, side);
    const int x = anchor.at(0).get<int>(), z = anchor.at(2).get<int>();
    std::set<std::pair<int, int>> occupied;
    for (const auto& item : home.at("placements"))
        occupied.emplace(static_cast<int>(number(item.at("x"), 0, 127)), static_cast<int>(number(item.at("z"), 0, 127)));
    int best = safe ? 2 * side : 2;
    auto result = Json::array();
    for (int row = 0; row < side; ++row) {
        for (int col = 0; col < side; ++col) {
            const int distance = std::abs(x - col) + std::abs(z - row);
            if (distance >= best || occupied.contains({col, row})) continue;
            result = {col, 0, row};
            best = distance;
            if (!best) return result;
        }
    }
    return result;
}

void arrive(Json& data, const Json& home, const Json& rules, bool required) {
    data.erase("location");
    const auto& modules = rules.at("estates").at("modules");
    const auto id = key(data.at("moduleId"));
    if (!modules.contains(id)) {
        if (required) throw Error("UNKNOWN_HOME_MODULE");
        return;
    }
    const auto& housing = rules.at("housing");
    const auto position = landing(home, housing, modules.at(id).at("safe"), true);
    // Full legacy grids must remain editable even if nobody can stand there.
    if (position.empty()) {
        if (required) throw Error("HOME_POINT_BLOCKED");
        return;
    }
    data["location"] = {{"target", "safe"}, {"position", position}, {"sceneId", housing.at("sceneId")}};
}

void choose(Json& state, Json& data, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"moduleId"});
    const auto id = key(args.at("moduleId"));
    const auto& spec = module(config, id);
    if (data.at("unlocked").contains(id)) throw Error("HOME_MODULE_UNLOCKED");
    if (number(state.at("housing").at("bestComfort")) < spec.value("requiresComfort", 0))
        throw Error("HOME_COMFORT_REQUIRED");
    if (spec.contains("requiresVisit") && !section(data, "visited").contains(key(spec.at("requiresVisit"))))
        throw Error("HOME_VISIT_REQUIRED");
    remember(data, "unlocked", id, now);
}

void seen(Json& data, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"moduleIds"});
    const auto& list = args.at("moduleIds");
    if (!list.is_array() || list.empty() || list.size() > max_modules) throw Error("INVALID_BATCH");
    std::set<std::string> ids;
    for (const auto& value : list) {
        const auto id = key(value);
        module(config, id);
        if (!ids.insert(id).second) throw Error("DUPLICATE_ID");
        if (!data.at("unlocked").contains(id)) throw Error("HOME_MODULE_LOCKED");
        remember(data, "seen", id, now);
    }
}

void change(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"moduleId"});
    const auto id = key(args.at("moduleId")), active = key(data.at("moduleId"));
    module(rules.at("estates"), id);
    if (active == id) throw Error("HOME_MODULE_ACTIVE");
    if (!data.at("unlocked").contains(id)) throw Error("HOME_MODULE_LOCKED");
    if (indoors(data)) throw Error("HOME_ROOM_ACTIVE");
    check_resident(state, now);
    const auto& plans = section(data, "layouts");
    if (!plans.contains(active) && plans.size() >= max_history && !plans.contains(id)) throw Error("HOME_MODULE_LIMIT");
    const auto layout = plans.contains(id) ? plans.at(id).at("placements") : Json::array();
    const auto previous = state.at("housing").at("placements");

    // Settle complete periods using the outgoing income. Normal editing
    // validates the incoming layout and starts a fresh production interval.
    housing::apply(state, "home.edit", {{"enabled", true}}, rules, now, false);
    housing::apply(state, "home.editReady", Json::object(), rules, now, false);
    housing::apply(state, "home.arrange", {{"placements", layout}}, rules, now, false);
    housing::apply(state, "home.edit", {{"enabled", false}}, rules, now, false);
    data["layouts"][active] = {{"placements", previous}, {"savedAt", now}};
    data.at("layouts").erase(id);
    data["moduleId"] = args.at("moduleId");
    data.erase("baseline");
    arrive(data, state.at("housing"), rules, false);
}

void close_unchanged(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"sceneId"});
    if (positive(args.at("sceneId")) != rules.at("housing").at("sceneId")) throw Error("UNKNOWN_HOME_SCENE");
    const auto& home = state.at("housing");
    if (home.at("mode") != "edit") throw Error("HOME_EDIT_REQUIRED");
    if (!data.contains("baseline") || data.at("baseline") != home.at("placements"))
        throw Error("HOME_LAYOUT_CHANGED");
    housing::apply(state, "home.edit", {{"enabled", false}}, rules, now, false);
    data.erase("baseline");
    arrive(data, state.at("housing"), rules, false);
}

void transfer(Json& data, const Json& home, const Json& args, const Json& rules) {
    fields(args, {"target"}, {"guid"});
    if (indoors(data)) throw Error("HOME_ROOM_ACTIVE");
    const auto current = key(data.at("moduleId"));
    const auto& spec = module(rules.at("estates"), current);
    const auto& housing = rules.at("housing");
    const auto& target = args.at("target");
    if ((target == "furniture") != args.contains("guid")) throw Error("UNKNOWN_HOME_POINT");
    if (target == "safe") return arrive(data, home, rules, true);
    Json destination;
    if (target == "door") {
        destination = spec.at("door");
    } else if (target == "furniture") {
        const auto index = static_cast<std::size_t>(number(args.at("guid"), 1, 128) - 1);
        const auto& items = home.at("placements");
        if (index >= items.size()) throw Error("UNKNOWN_HOME_POINT");
        const auto& item = items.at(index);
        const auto id = key(item.at("furnitureId"));
        if (!housing.at("furniture").contains(id) || !home.at("furniture").contains(id))
            throw Error("UNKNOWN_HOME_POINT");
        destination = {item.at("x"), 0, item.at("z")};
    } else throw Error("UNKNOWN_HOME_POINT");
    const auto pos = landing(home, housing, destination, false);
    if (pos.empty()) throw Error("HOME_POINT_BLOCKED");
    data["location"] = {{"target", target}, {"sceneId", housing.at("sceneId")}, {"position", pos}};
    if (args.contains("guid")) data["location"]["guid"] = args.at("guid");
}

void jump(const Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"indoor"});
    if (!args.at("indoor").is_boolean()) throw Error("INVALID_FIELDS");
    const auto id = key(data.at("moduleId"));
    const auto& spec = module(rules.at("estates"), id);
    if (!args.at("indoor").get<bool>()) {
        if (!indoors(data)) throw Error("HOME_ROOM_REQUIRED");
        data.erase("location");
        return transfer(data, state.at("housing"), {{"target", "door"}}, rules);
    }
    check_resident(state, now);
    const auto& location = section(data, "location");
    if (location.empty()) throw Error("HOME_LOCATION_REQUIRED");
    if (indoors(data)) throw Error("HOME_ROOM_ACTIVE");
    const auto& housing = rules.at("housing");
    if (location.at("target") != "door" || location.at("sceneId") != housing.at("sceneId") ||
        location.at("position") != landing(state.at("housing"), housing, spec.at("door"), false))
        throw Error("HOME_DOOR_REQUIRED");
    data["location"] = {{"target", "room"}, {"position", spec.at("roomSafe")}, {"sceneId", spec.at("roomSceneId")}};
    remember(data, "visited", id, now);
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "estates");
    if (config.empty()) return;
    fields(config, {"defaultModuleId", "modules"});
    const auto& home = section(rules, "housing");
    if (home.empty()) throw Error("HOUSING_DISABLED");
    const auto side = positive(home.at("gridSize"));
    const auto& modules = section(config, "modules");
    if (modules.empty() || modules.size() > max_modules) throw Error("HOME_MODULE_LIMIT");
    const auto initial = key(config.at("defaultModuleId"));
    module(config, initial);
    std::set<int> rooms{positive(home.at("sceneId"))};
    for (const auto& [id, spec] : modules.items()) {
        identifier(id);
        fields(spec, {"name", "safe", "door", "roomSceneId", "roomSafe", "note"},
               {"requiresComfort", "requiresVisit"});
        text(spec.at("name"), 64);
        text(spec.at("note"), 512);
        for (auto point : {"safe", "door", "roomSafe"}) grid_point(spec.at(point), side);
        if (spec.at("safe") == spec.at("door")) throw Error("INVALID_HOME_POINT");
        const auto room = positive(spec.at("roomSceneId"));
        if (!rooms.insert(room).second || section(rules, "scenes").contains(std::to_string(room)))
            throw Error("UNKNOWN_HOME_SCENE");
        if (initial == id && (spec.contains("requiresVisit") || spec.contains("requiresComfort")))
            throw Error("HOME_MODULE_LOCKED");
        if (spec.contains("requiresComfort")) number(spec.at("requiresComfort"), 1, 128 * 10000);
        auto current = id;
        std::set<std::string> chain;
        while (module(config, current).contains("requiresVisit")) {
            if (!chain.insert(current).second) throw Error("HOME_MODULE_CYCLE");
            current = key(modules.at(current).at("requiresVisit"));
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "estates");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "estates.choose" && action != "estates.change" && action != "estates.seen" &&
        action != "estates.noChange" && action != "estates.init" && action != "estates.transfer" &&
        action != "estates.jump") return false;
    const auto& config = section(rules, "estates");
    if (config.empty()) throw Error("ESTATES_DISABLED");
    const auto& home = section(state, "housing");
    if (home.empty()) throw Error("HOME_REQUIRED");
    if (action != "estates.noChange" && home.at("mode") != "view") throw Error("HOME_EDIT_ACTIVE");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
    check_time(state, now);
    auto next = state;
    auto& data = bind_home(next, config, now);
    if (action == "estates.choose") choose(next, data, args, config, now);
    else if (action == "estates.seen") seen(data, args, config, now);
    else if (action == "estates.change") change(next, data, args, rules, now);
    else if (action == "estates.noChange") close_unchanged(next, data, args, rules, now);
    else if (action == "estates.transfer") transfer(data, next.at("housing"), args, rules);
    else if (action == "estates.jump") jump(next, data, args, rules, now);
    else {
        fields(args, {});
        arrive(data, next.at("housing"), rules, true);
    }
    state.swap(next);
    return true;
}

void after(Json& state, std::string_view action, const Json& rules, std::int64_t now) {
    const auto& config = section(rules, "estates");
    if (config.empty()) return;
    if (action == "scene.enter" || action == "waypoint.teleport") {
        if (state.contains("estates")) state.at("estates").erase("location");
        return;
    }
    if (action == "residents.summon" || action == "residents.talk" || action == "residents.finish") {
        if (indoors(section(state, "estates"))) throw Error("HOME_ROOM_ACTIVE");
        return;
    }
    if (action != "home.enter" && action != "home.edit") return;
    check_time(state, now);
    auto& data = bind_home(state, config, now);
    const auto& home = state.at("housing");
    if (action == "home.edit" && home.at("mode") == "opening") {
        if (indoors(data)) throw Error("HOME_ROOM_ACTIVE");
        data["baseline"] = home.at("placements");
        data.erase("location");
    } else if (home.at("mode") == "view") {
        data.erase("baseline");
        arrive(data, home, rules, false);
    }
}
} // namespace io::xiaohua::domain::estates
