#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include "collision.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

namespace io::xiaohua::domain::devices {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::Box;
using collision::Point;
using collision::point;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_instances = 16;
constexpr std::size_t max_history = 1024;

std::string key(const Json& value) {
    return std::to_string(positive(value));
}

Box volume(const Json& spec, int margin = 0) {
    const auto center = point(spec.at("position"));
    const auto extents = spec.contains("extents") ? point(spec.at("extents")) : Point{};
    Box box{center, center};
    for (std::size_t i = 0; i < 3; ++i) {
        box.low[i] -= extents[i] + margin;
        box.high[i] += extents[i] + margin;
    }
    return box;
}

bool overlaps(const Box& a, const Box& b) {
    for (std::size_t i = 0; i < 3; ++i)
        if (a.low[i] > b.high[i] || b.low[i] > a.high[i]) return false;
    return true;
}

bool contains(const Box& box, const Json& position) {
    const auto p = point(position);
    return box.intersects(p, p);
}

const Json& local_scene(const Json& rules, const Json& spec) {
    const auto& scenes = section(rules, "scenes");
    const auto scene = key(spec.at("sceneId"));
    if (!scenes.contains(scene)) throw Error("UNKNOWN_SCENE");
    return scenes.at(scene);
}

// Retain an unobstructed one-grid shell around each authorized barrier.
// A character can walk around all six faces, even with every barrier on.
void clear_space(const Json& scene, const Box& space, const collision::Obstacles& walls) {
    const auto origin = point(scene.at("spawn"));
    const auto radius = collision::square(positive(scene.at("radius")));
    for (unsigned mask = 0; mask < 8; ++mask) {
        Point corner{};
        for (std::size_t i = 0; i < 3; ++i) corner[i] = (mask & (1U << i)) ? space.high[i] : space.low[i];
        if (collision::distance_squared(origin, corner) > radius) throw Error("OUTSIDE_SCENE");
        for (const auto axis : corner)
            if (std::abs(axis) > collision::max_coordinate) throw Error("OUTSIDE_SCENE");
    }
    for (const auto& other : walls.boxes())
        if (overlaps(space, other)) throw Error("SCENE_OBSTRUCTED");
}

void protected_sites(const Json& rules, const Json& spec, const Box& area) {
    const auto& scene = local_scene(rules, spec);
    auto keep_free = [&](const Json& pos) {
        if (contains(area, pos)) throw Error("DEVICE_SITE_CONFLICT");
    };
    keep_free(scene.at("spawn"));
    for (const auto& entity : section(scene, "entities")) keep_free(entity.at("position"));
    if (scene.contains("zones")) for (const auto& zone : scene.at("zones")) keep_free(zone.at("position"));
    const auto& id = spec.at("sceneId");
    const auto& facilities = section(rules, "facilities");
    for (auto group : {"chairs", "trees"})
        for (const auto& entry : section(facilities, group))
            if (entry.at("sceneId") == id) keep_free(entry.at("position"));
    for (const auto& field : section(rules, "field"))
        if (field.at("sceneId") == id) keep_free(field.at("anchor"));
    for (const auto& car : section(facilities, "vehicles")) {
        if (car.at("sceneId") != id) continue;
        const auto& stops = car.at("stations");
        for (std::size_t n = 1; n < stops.size(); ++n)
            if (area.intersects(point(stops.at(n - 1).at("position")), point(stops.at(n).at("position"))))
                throw Error("DEVICE_SITE_CONFLICT");
    }
    const auto& world_scene = section(section(section(rules, "world"), "scenes"), key(id));
    for (const auto& entry : section(world_scene, "points")) {
        const auto& pos = entry.at("position");
        bool inside = true;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto v = pos.at(i).get<double>();
            if (v < static_cast<double>(area.low[i]) || v > static_cast<double>(area.high[i])) inside = false;
        }
        if (inside) throw Error("DEVICE_SITE_CONFLICT");
    }
}

Box water_and_rescue(const Json& pool) {
    Box result{point(pool.at("min")), point(pool.at("max"))};
    const auto shore = point(pool.at("revive"));
    for (std::size_t i = 0; i < 3; ++i) {
        result.low[i] = std::min(result.low[i], shore[i]);
        result.high[i] = std::max(result.high[i], shore[i]);
    }
    return result;
}

void validate_site(const Json& spec, const Json& rules) {
    const auto& scene = local_scene(rules, spec);
    const collision::Obstacles walls(scene);
    const auto& water = section(section(rules, "hazards"), "water");
    const auto area = volume(spec);
    const auto shell = volume(spec, spec.at("kind") == "barrier" ? 1 : 0);
    clear_space(scene, shell, walls);
    protected_sites(rules, spec, area);
    for (const auto& pool : water)
        if (pool.at("sceneId") == spec.at("sceneId") && overlaps(shell, water_and_rescue(pool)))
            throw Error("DEVICE_SITE_CONFLICT");
    for (const auto& other : section(rules, "devices")) {
        if (&other == &spec || other.at("sceneId") != spec.at("sceneId")) continue;
        if (overlaps(shell, volume(other))) throw Error("DEVICE_SITE_CONFLICT");
    }
    if (spec.at("kind") != "platform") return;
    auto previous = point(spec.at("position"));
    std::set<Point> seen{previous};
    for (const auto& position : spec.at("route")) {
        const auto next = point(position);
        if (!seen.insert(next).second) throw Error("INVALID_DEVICE_ROUTE");
        clear_space(scene, {next, next}, walls);
        protected_sites(rules, spec, {next, next});
        if (collision::distance_squared(previous, next) > collision::square(positive(scene.at("maxStep"))))
            throw Error("SCENE_STEP_TOO_LARGE");
        if (walls.blocked(previous, next)) throw Error("SCENE_OBSTRUCTED");
        for (const auto& pool : water)
            if (pool.at("sceneId") == spec.at("sceneId") && water_and_rescue(pool).intersects(previous, next))
                throw Error("DEVICE_SITE_CONFLICT");
        for (const auto& other : section(rules, "devices")) {
            if (&other == &spec || other.at("sceneId") != spec.at("sceneId")) continue;
            if (volume(other).intersects(previous, next)) throw Error("DEVICE_SITE_CONFLICT");
            if (other.contains("route") && other.at("route").back() == position) throw Error("DEVICE_SITE_CONFLICT");
        }
        previous = next;
    }
}

bool current(const Json& instance, const Json& config, const std::string& id, std::int64_t now) {
    return config.contains(id) && instance.at("definition") == config.at(id) &&
           number(instance.at("expiresAt"), 1, last_second) > now;
}

void available(const Json& state, const Json& spec, std::int64_t now) {
    const auto& scene = section(state, "scene");
    if (scene.value("sceneId", Json(0)) != spec.at("sceneId")) throw Error("WRONG_SCENE");
    if (number(scene.at("lastAt"), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
}

void reach(const Json& state, const Json& rules, const Json& spec, std::int64_t now, bool opening) {
    available(state, spec, now);
    const auto& pos = state.at("scene").at("position");
    const auto start = point(pos), target = point(spec.at("position"));
    if (contains(volume(spec), pos)) throw Error("DEVICE_OCCUPIED");
    if (collision::distance_squared(start, target) > collision::square(positive(spec.at("range"))))
        throw Error("ENTITY_TOO_FAR");
    if (collision::Obstacles(local_scene(rules, spec)).blocked(start, target)) throw Error("SCENE_OBSTRUCTED");
    const auto& config = section(rules, "devices");
    for (const auto& [id, instance] : section(section(state, "devices"), "instances").items()) {
        if (!current(instance, config, id, now) || instance.at("enabled") != true) continue;
        const auto& other = config.at(id);
        if (&other != &spec && other.at("sceneId") == spec.at("sceneId") && other.at("kind") == "barrier" &&
            volume(other).intersects(start, target)) throw Error("SCENE_OBSTRUCTED");
    }
    if (opening && spec.contains("requiresFlag") &&
        !section(state.at("scene"), "flags").contains(key(spec.at("requiresFlag")))) throw Error("DEVICE_FLAG_REQUIRED");
}

void activate(Json& data, int id, std::int64_t now, Signals& signals) {
    const auto& ledger = section(data, "activated");
    const auto index = std::to_string(id);
    if (ledger.contains(index)) return;
    if (ledger.size() >= max_history) throw Error("HISTORY_FULL");
    data["activated"][index] = now;
    signals.push_back({"device.activate", id});
}

void place(Json& state, const Json& args, const Json& rules, std::int64_t now, Signals& signals) {
    fields(args, {"deviceId"});
    const auto id = key(args.at("deviceId"));
    const auto& config = section(rules, "devices");
    if (!config.contains(id)) throw Error("UNKNOWN_DEVICE");
    const auto& spec = config.at(id);
    auto& data = state.at("devices");
    if (!data.contains("instances")) data["instances"] = Json::object();
    auto& items = data.at("instances");
    for (auto it = items.begin(); it != items.end();) {
        if (!current(*it, config, it.key(), now)) it = items.erase(it);
        else ++it;
    }
    if (items.contains(id)) throw Error("DEVICE_ALREADY_PLACED");
    if (items.size() >= max_instances) throw Error("DEVICE_LIMIT");
    reach(state, rules, spec, now, true);
    // Instance handles never recycle. Skip existing scene identifiers,
    // including configured actors and the current player's vehicle.
    const auto& entities = local_scene(rules, spec).at("entities");
    const auto& car = section(section(state, "facilities"), "vehicle");
    auto handle = number(data.value("lastEntityId", Json(2000000000)), 2000000000, INT32_MAX);
    do {
        if (handle == INT32_MAX) throw Error("DEVICE_LIMIT");
        ++handle;
    } while (entities.contains(std::to_string(handle)) || car.value("entityId", Json(0)) == handle);
    const auto expiration = now + positive(spec.at("seconds"));
    if (expiration > last_second) throw Error("INVALID_TIME");
    const bool lit = spec.at("kind") == "lamp";
    economy::consume(state, spec.at("cost"));
    data["lastEntityId"] = handle;
    items[id] = {{"deviceId", args.at("deviceId")}, {"entityId", handle}, {"sceneId", spec.at("sceneId")},
                 {"kind", spec.at("kind")}, {"position", spec.at("position")}, {"definition", spec},
                 {"createdAt", now}, {"expiresAt", expiration}, {"enabled", lit},
                 {"readyAt", lit ? now + positive(spec.at("cooldownSeconds")) : now}};
    if (lit) activate(data, identifier(id), now, signals);
}

void check_control(const Json& state, const Json& spec, const Json& instance, const Json& rules,
                   std::int64_t now, bool forward) {
    if (number(instance.at("readyAt"), 0, last_second) > now) throw Error("DEVICE_COOLDOWN");
    if (spec.at("kind") != "platform") return reach(state, rules, spec, now, forward);
    available(state, spec, now);
    const auto& world = section(state, "world");
    if (!world.contains("activeAvatarId") || !section(world, "avatars").contains(key(world.at("activeAvatarId"))))
        throw Error("EMPTY_ROSTER");
    const auto& route = spec.at("route");
    const auto& expected = forward ? spec.at("position") : route.back();
    if (state.at("scene").at("position") != expected || instance.at("position") != expected)
        throw Error("DEVICE_POSITION_REQUIRED");
    // The return trip is available even when the lamp was taken down.
    if (forward && spec.contains("requiresLamp")) {
        const auto id = key(spec.at("requiresLamp"));
        const auto& lamp = section(section(state.at("devices"), "instances"), id);
        if (lamp.empty() || !current(lamp, section(rules, "devices"), id, now) || lamp.at("enabled") != true)
            throw Error("DEVICE_LAMP_REQUIRED");
    }
}

void carry(Json& state, const Json& spec, Json& instance, const Json& rules,
           std::int64_t now, bool forward, bool admin, Signals& signals) {
    const auto& route = spec.at("route");
    const auto adjusted = overlay(state, rules, now);
    auto move = [&](const Json& position) {
        scenes::apply(state, "scene.move", {{"position", position}}, adjusted ? *adjusted : rules, now, admin, signals);
    };
    if (forward) {
        for (const auto& stop : route) move(stop);
    } else {
        for (std::size_t i = route.size(); i > 1; --i) move(route.at(i - 2));
        move(spec.at("position"));
    }
    instance["position"] = state.at("scene").at("position");
    if (state.contains("facilities")) state.at("facilities").erase("chair");
}

void operate(Json& state, const Json& args, const Json& rules, std::int64_t now,
             bool remove, bool admin, Signals& signals) {
    if (remove) fields(args, {"entityId"});
    else fields(args, {"entityId", "enabled"});
    const auto handle = positive(args.at("entityId"));
    auto& data = state.at("devices");
    if (!data.contains("instances")) throw Error("DEVICE_NOT_FOUND");
    auto& items = data.at("instances");
    const auto it = std::find_if(items.begin(), items.end(), [&](const Json& item) {
        return item.at("entityId") == handle;
    });
    if (it == items.end()) throw Error("DEVICE_NOT_FOUND");
    // Removal never moves the player, invokes a script or refunds an item.
    // Allow it from either side of a wall and after retiring its definition.
    if (remove) {
        items.erase(it);
        return;
    }
    auto& instance = *it;
    const auto& config = section(rules, "devices");
    if (number(instance.at("expiresAt"), 1, last_second) <= now) throw Error("DEVICE_EXPIRED");
    if (!current(instance, config, it.key(), now)) throw Error("DEVICE_CHANGED");
    if (!args.at("enabled").is_boolean()) throw Error("INVALID_DEVICE_STATE");
    const bool enable = args.at("enabled").get<bool>();
    if (instance.at("enabled") == enable) throw Error("DEVICE_UNCHANGED");
    const auto& spec = config.at(it.key());
    check_control(state, spec, instance, rules, now, enable);
    if (spec.at("kind") == "platform") carry(state, spec, instance, rules, now, enable, admin, signals);
    instance["enabled"] = enable;
    instance["readyAt"] = std::min(number(instance.at("expiresAt"), 1, last_second), now + positive(spec.at("cooldownSeconds")));
    if (enable) activate(data, identifier(it.key()), now, signals);
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "devices");
    if (config.empty()) return;
    if (config.size() > 128) throw Error("TOO_MANY_DEVICES");
    const SignalSources sources(rules);
    std::map<int, std::size_t> counts;
    for (const auto& [id, spec] : config.items()) {
        identifier(id);
        fields(spec, {"kind", "name", "sceneId", "position", "range", "cost", "seconds", "cooldownSeconds"},
               {"requiresFlag", "requiresLamp", "extents", "route"});
        const auto& scene = local_scene(rules, spec);
        text(spec.at("name"), 64);
        point(spec.at("position"));
        number(spec.at("range"), 1, positive(scene.at("maxStep")));
        const auto duration = number(spec.at("seconds"), 2, 3600);
        number(spec.at("cooldownSeconds"), 1, duration - 1);
        economy::validate_bundle(spec.at("cost"), rules);
        if (spec.contains("requiresFlag") && !sources.contains("scene.flag", positive(spec.at("requiresFlag"))))
            throw Error("UNKNOWN_SCENE_FLAG");
        const auto& kind = spec.at("kind");
        if (kind != "lamp" && kind != "barrier" && kind != "platform") throw Error("INVALID_DEVICE_KIND");
        if ((kind == "barrier") != spec.contains("extents") || (kind == "platform") != spec.contains("route") ||
            (kind != "platform" && spec.contains("requiresLamp"))) throw Error("INVALID_DEVICE_KIND");
        if (kind == "barrier") {
            for (auto half : point(spec.at("extents")))
                if (half < 1 || half > 3) throw Error("INVALID_DEVICE_BOX");
            const auto fixed = collision::Obstacles(scene).boxes().size();
            if (++counts[positive(spec.at("sceneId"))] + fixed > 32) throw Error("TOO_MANY_DEVICES");
        }
        if (kind == "platform") {
            const auto& route = spec.at("route");
            if (!route.is_array() || route.empty() || route.size() > 8) throw Error("INVALID_DEVICE_ROUTE");
            if (spec.contains("requiresLamp")) {
                const auto& lamp = section(config, key(spec.at("requiresLamp")));
                if (lamp.value("kind", "") != "lamp" || lamp.at("sceneId") != spec.at("sceneId"))
                    throw Error("INVALID_DEVICE_LAMP");
            }
        }
    }
    for (const auto& spec : config) validate_site(spec, rules);
}

Json catalog(const Json& rules) {
    return section(rules, "devices");
}

Json visible(const Json& state, const Json& source, std::int64_t now) {
    auto result = Json::array();
    const auto& scene = section(state, "scene");
    if (!scene.contains("sceneId")) return result;
    const auto& config = section(source, "devices");
    const auto& data = section(state, "devices");
    const auto& items = section(data, "instances");
    if (items.size() > max_instances) throw Error("DEVICE_LIMIT");
    for (const auto& [id, item] : items.items()) {
        if (item.at("sceneId") != scene.at("sceneId") || !current(item, config, id, now)) continue;
        const auto& spec = config.at(id);
        const bool enabled = item.at("enabled").get<bool>();
        bool ready = number(data.at("lastAt"), 0, last_second) <= now;
        try {
            check_control(state, spec, item, source, now, !enabled);
        } catch (const Error&) {
            ready = false;
        }
        result.push_back({{"id", item.at("entityId")}, {"deviceId", identifier(id)}, {"name", spec.at("name")},
                          {"kind", spec.at("kind")}, {"position", item.at("position")},
                          {"state", enabled ? 2 : 1}, {"available", ready}});
    }
    return result;
}

std::optional<Json> overlay(const Json& state, const Json& source, std::int64_t now) {
    const auto& scene = section(state, "scene");
    if (!scene.contains("sceneId")) return std::nullopt;
    const auto& config = section(source, "devices");
    const auto& items = section(section(state, "devices"), "instances");
    if (items.size() > max_instances) throw Error("DEVICE_LIMIT");
    std::optional<Json> projected;
    for (const auto& [id, instance] : items.items()) {
        if (instance.at("sceneId") != scene.at("sceneId") || instance.at("enabled") != true ||
            instance.at("kind") != "barrier" || !current(instance, config, id, now)) continue;
        const auto& spec = config.at(id);
        if (spec.at("sceneId") != scene.at("sceneId") || spec.at("kind") != "barrier") throw Error("INVALID_DEVICE_STATE");
        if (!projected) projected = source;
        auto& list = projected->at("scenes").at(key(scene.at("sceneId")))["obstacles"];
        if (list.size() >= 32) throw Error("TOO_MANY_DEVICES");
        const auto box = volume(spec);
        list.push_back({{"min", box.low}, {"max", box.high}});
    }
    return projected;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "devices.place" && action != "devices.set" && action != "devices.remove") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& data = section(state, "devices");
    if (number(data.value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    auto next = state;
    next["devices"]["lastAt"] = now;
    Signals pending;
    if (action == "devices.place") place(next, args, rules, now, pending);
    else operate(next, args, rules, now, action == "devices.remove", admin, pending);
    if (!admin) signals.insert(signals.end(), pending.begin(), pending.end());
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::devices
