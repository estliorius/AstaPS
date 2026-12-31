#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include "collision.hpp"
#include "quantities.hpp"
#include <set>

namespace io::xiaohua::domain::facilities {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::point;
constexpr std::int64_t last_second = 253402300799;
constexpr std::int64_t reservation_seconds = 15;

std::int64_t deadline(std::int64_t now, std::int64_t seconds) {
    if (now > last_second - seconds) throw Error("INVALID_TIME");
    return now + seconds;
}

const Json& definition(const Json& rules, std::string_view group, const Json& id) {
    const auto& table = section(section(rules, "facilities"), group);
    const auto it = table.find(std::to_string(positive(id)));
    if (it == table.end()) throw Error("UNKNOWN_FACILITY");
    return *it;
}

const Json& scene_for(const Json& rules, const Json& id) {
    const auto& scenes = section(rules, "scenes");
    const auto it = scenes.find(std::to_string(positive(id)));
    if (it == scenes.end()) throw Error("UNKNOWN_SCENE");
    return *it;
}

void check_point(const Json& scene, const Json& target) {
    if (collision::distance_squared(point(scene.at("spawn")), point(target)) >
        collision::square(positive(scene.at("radius")))) throw Error("OUTSIDE_SCENE");
    collision::Obstacles(scene).require_free(target);
}

void check_route(const Json& route, const Json& scene) {
    fields(route, {"sceneId", "name", "cooldownSeconds", "stations"});
    number(route.at("cooldownSeconds"), 1, 86400);
    const auto& stops = route.at("stations");
    if (!stops.is_array() || stops.size() < 2 || stops.size() > 16) throw Error("INVALID_ROUTE");
    const collision::Obstacles walls(scene);
    std::set<collision::Point> seen;
    collision::Point previous{};
    for (const auto& stop : stops) {
        fields(stop, {"name", "position"});
        text(stop.at("name"), 32);
        check_point(scene, stop.at("position"));
        const auto destination = point(stop.at("position"));
        if (!seen.empty()) {
            if (collision::distance_squared(previous, destination) > collision::square(positive(scene.at("maxStep"))))
                throw Error("SCENE_STEP_TOO_LARGE");
            if (walls.blocked(previous, destination)) throw Error("SCENE_OBSTRUCTED");
        }
        if (!seen.insert(destination).second) throw Error("INVALID_ROUTE");
        previous = destination;
    }
}

void check_location(const Json& state, const Json& rules, const Json& spec, const Json& target,
                    std::int64_t range, std::int64_t now) {
    const auto& record = section(state, "scene");
    if (!record.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    if (record.at("sceneId") != spec.at("sceneId")) throw Error("WRONG_SCENE");
    if (number(record.at("lastAt"), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    const auto& scene = scene_for(rules, record.at("sceneId"));
    const auto& position = record.at("position");
    check_point(scene, position);
    if (collision::distance_squared(point(position), point(target)) > collision::square(range))
        throw Error("ENTITY_TOO_FAR");
    if (collision::Obstacles(scene).blocked(point(position), point(target))) throw Error("SCENE_OBSTRUCTED");
}

int avatar(const Json& state) {
    const auto& world = section(state, "world");
    if (!world.contains("activeAvatarId")) throw Error("EMPTY_ROSTER");
    const int id = positive(world.at("activeAvatarId"));
    if (!section(world, "avatars").contains(std::to_string(id))) throw Error("AVATAR_NOT_OWNED");
    return id;
}

void chair(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    fields(args, {"chairId"});
    const auto id = positive(args.at("chairId"));
    auto& data = state.at("facilities");
    const auto& saved = section(data, "chair");
    if (action != "facilities.reserve" && saved.value("chairId", 0) != id) throw Error("CHAIR_NOT_RESERVED");
    if (action == "facilities.stand") {
        data.erase("chair");
        return;
    }
    const auto& spec = definition(rules, "chairs", args.at("chairId"));
    check_location(state, rules, spec, spec.at("position"), positive(spec.at("range")), now);
    const auto actor = avatar(state);
    if (action == "facilities.reserve") {
        if (!saved.empty() && number(saved.at("expiresAt"), 0, last_second) > now) throw Error("CHAIR_RESERVED");
        data["chair"] = {{"chairId", id}, {"sceneId", spec.at("sceneId")}, {"avatarId", actor},
                         {"position", spec.at("position")}, {"direction", spec.at("direction")},
                         {"sitting", false}, {"expiresAt", deadline(now, reservation_seconds)}};
        return;
    }
    if (number(saved.at("expiresAt"), 0, last_second) <= now) throw Error("CHAIR_EXPIRED");
    if (saved.at("sceneId") != spec.at("sceneId") || saved.at("position") != spec.at("position") ||
        saved.at("direction") != spec.at("direction") || saved.at("avatarId") != actor)
        throw Error("CHAIR_NOT_RESERVED");
    scenes::apply(state, "scene.move", {{"position", saved.at("position")}}, rules, now, admin, signals);
    data.at("chair")["sitting"] = true;
    data.at("chair").erase("expiresAt");
}

void harvest(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"treeId"});
    const auto& spec = definition(rules, "trees", args.at("treeId"));
    check_location(state, rules, spec, spec.at("position"), positive(spec.at("range")), now);
    const auto id = std::to_string(positive(args.at("treeId")));
    auto& data = state.at("facilities");
    const auto& history = section(data, "trees");
    if (history.contains(id)) {
        if (number(history.at(id).at("readyAt"), 0, last_second) > now) throw Error("TREE_COOLDOWN");
    } else if (history.size() >= 1024) throw Error("HISTORY_FULL");
    const auto ready = deadline(now, positive(spec.at("cooldownSeconds")));
    economy::grant(state, spec.at("rewards"), rules);
    data["trees"][id] = {{"readyAt", ready}, {"harvestedAt", now}};
}

void exchange(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"itemId", "count"});
    const auto& offer = definition(rules, "wood", args.at("itemId"));
    const auto& home = section(state, "housing");
    if (home.empty()) throw Error("HOME_REQUIRED");
    if (home.at("mode") != "view") throw Error("HOME_EDIT_ACTIVE");
    if (number(home.at("lastAt"), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    const auto key = std::to_string(positive(args.at("itemId")));
    const auto& history = section(state.at("facilities"), "wood");
    if (!history.contains(key) && history.size() >= 128) throw Error("HISTORY_FULL");
    const auto count = number(args.at("count"), 1, 10000);
    const auto total = wood_used(state, key, now) + count;
    if (total > positive(offer.at("dailyLimit"))) throw Error("LIMIT_REACHED");
    economy::consume(state, quantities::total(offer.at("cost"), count));
    economy::grant(state, {{key, count}}, rules);
    state["facilities"]["wood"][key] = {{"period", economy::period(now, "daily")}, {"used", total}};
}

int station(const Json& route, const Json& value) {
    return static_cast<int>(number(value, 1, static_cast<std::int64_t>(route.at("stations").size())));
}

const Json& coordinates(const Json& route, int stop) {
    return route.at("stations").at(static_cast<std::size_t>(stop - 1)).at("position");
}

void vehicle(Json& state, std::string_view action, const Json& args, const Json& rules,
             std::int64_t now, bool admin, Signals& signals) {
    auto& data = state.at("facilities");
    if (action == "facilities.create") {
        fields(args, {"vehicleId", "stationId"});
        if (data.contains("vehicle")) throw Error("VEHICLE_EXISTS");
        const auto& route = definition(rules, "vehicles", args.at("vehicleId"));
        const auto stop = station(route, args.at("stationId"));
        const auto& pos = coordinates(route, stop);
        check_location(state, rules, route, pos, 0, now);
        const auto entity = number(data.value("lastEntityId", Json(1000000)), 1000000, INT32_MAX - 1) + 1;
        data["lastEntityId"] = entity;
        data["vehicle"] = {{"vehicleId", args.at("vehicleId")}, {"entityId", entity}, {"sceneId", route.at("sceneId")},
                           {"stationId", stop}, {"position", pos}, {"aboard", false}};
        return;
    }
    if (action == "facilities.ride") fields(args, {"entityId", "stationId"});
    else fields(args, {"entityId"});
    const auto entity = positive(args.at("entityId"));
    if (!data.contains("vehicle") || data.at("vehicle").at("entityId") != entity) throw Error("UNKNOWN_VEHICLE");
    auto& car = data.at("vehicle");
    const bool aboard = car.at("aboard").get<bool>();
    // Exits remain possible after the route has been retired or changed.
    if (action == "facilities.dismiss") {
        data.erase("vehicle");
        return;
    }
    if (action == "facilities.leave") {
        if (!aboard) throw Error("NOT_ABOARD");
        car["aboard"] = false;
        car.erase("avatarId");
        return;
    }
    const auto& route = definition(rules, "vehicles", car.at("vehicleId"));
    const auto from = station(route, car.at("stationId"));
    const auto& pos = coordinates(route, from);
    if (car.at("sceneId") != route.at("sceneId") || car.at("position") != pos) throw Error("STALE_VEHICLE");
    check_location(state, rules, route, pos, 0, now);
    if (action == "facilities.board") {
        data.erase("chair");
        car["avatarId"] = avatar(state);
        car["aboard"] = true;
        return;
    }
    if (!aboard || car.at("avatarId") != avatar(state)) throw Error("NOT_ABOARD");
    const auto to = station(route, args.at("stationId"));
    if (from == to) throw Error("SAME_STATION");
    if (number(data.value("rideReadyAt", Json(0)), 0, last_second) > now) throw Error("VEHICLE_COOLDOWN");
    const int direction = from < to ? 1 : -1;
    for (int stop = from + direction; stop != to + direction; stop += direction) {
        scenes::apply(state, "scene.move", {{"position", coordinates(route, stop)}}, rules, now, admin, signals);
    }
    car["position"] = coordinates(route, to);
    car["stationId"] = to;
    data["rideReadyAt"] = deadline(now, positive(route.at("cooldownSeconds")));
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "facilities");
    fields(config, {}, {"chairs", "trees", "wood", "vehicles"});
    for (std::string_view group : {"chairs", "trees", "vehicles", "wood"}) {
        const auto& table = section(config, group);
        if (table.size() > (group == "trees" ? 1024U : 128U)) throw Error("TOO_MANY_FACILITIES");
        for (const auto& [id, spec] : table.items()) {
            identifier(id);
            if (!spec.contains("name")) throw Error("MISSING_FIELD");
            text(spec.at("name"), 64);
            if (group == "wood") {
                fields(spec, {"name", "cost", "dailyLimit"});
                if (section(rules, "housing").empty()) throw Error("HOME_REQUIRED");
                economy::validate_bundle(spec.at("cost"), rules);
                if (spec.at("cost").contains(id)) throw Error("INVALID_WOOD_COST");
                quantities::total(spec.at("cost"), number(spec.at("dailyLimit"), 1, 10000));
                continue;
            }
            if (!spec.contains("sceneId")) throw Error("MISSING_FIELD");
            const auto& scene = scene_for(rules, spec.at("sceneId"));
            if (group == "vehicles") {
                check_route(spec, scene);
                continue;
            }
            if (group == "trees") {
                fields(spec, {"name", "sceneId", "position", "range", "cooldownSeconds", "rewards"});
                economy::validate_bundle(spec.at("rewards"), rules);
                number(spec.at("cooldownSeconds"), 1, 86400);
            } else {
                fields(spec, {"name", "sceneId", "position", "range", "direction"});
                number(spec.at("direction"), 0, 359);
            }
            number(spec.at("range"), 1, positive(scene.at(group == "trees" ? "radius" : "maxStep")));
            check_point(scene, spec.at("position"));
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "facilities");
}

std::int64_t wood_used(const Json& state, const std::string& key, std::int64_t now) {
    const auto& record = section(section(section(state, "facilities"), "wood"), key);
    if (record.empty()) return 0;
    const auto current = economy::period(now, "daily");
    const auto previous = number(record.at("period"));
    if (previous > current) throw Error("CLOCK_ROLLBACK");
    return current == previous ? positive(record.at("used")) : 0;
}

bool occupied(const Json& state) {
    const auto& data = section(state, "facilities");
    return section(data, "chair").value("sitting", false) || section(data, "vehicle").value("aboard", false);
}

void after(Json& state, std::string_view action, const Signals& signals) {
    if (!state.contains("facilities")) return;
    auto& data = state.at("facilities");
    if (action == "scene.enter" || action == "waypoint.teleport" || action == "home.enter" ||
        std::any_of(signals.begin(), signals.end(), [](const Signal& event) { return event.type == "scene.enter"; })) {
        data.erase("chair");
        data.erase("vehicle");
    } else if (action == "scene.move" || action.starts_with("team.")) {
        if (!section(data, "chair").value("sitting", false)) data.erase("chair");
    }
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    const bool seat = action == "facilities.reserve" || action == "facilities.sit" || action == "facilities.stand";
    const bool car = action == "facilities.create" || action == "facilities.board" || action == "facilities.ride" ||
                     action == "facilities.leave" || action == "facilities.dismiss";
    if (!seat && !car && action != "facilities.harvest" && action != "facilities.exchange") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& data = section(state, "facilities");
    if (number(data.value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    if (occupied(state) && action != "facilities.stand" && action != "facilities.ride" &&
        action != "facilities.leave" && action != "facilities.dismiss" && action != "facilities.exchange")
        throw Error("FACILITY_OCCUPIED");

    // A multi-stop ride can fire scripts at intermediate stations. Publish
    // neither the partial movement nor its signals if a later step fails.
    auto next = state;
    Signals pending;
    next["facilities"]["lastAt"] = now;
    if (seat) chair(next, action, args, rules, now, admin, pending);
    else if (car) vehicle(next, action, args, rules, now, admin, pending);
    else if (action == "facilities.harvest") harvest(next, args, rules, now);
    else exchange(next, args, rules, now);
    signals.insert(signals.end(), pending.begin(), pending.end());
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::facilities
