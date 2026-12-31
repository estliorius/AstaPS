#include <io/xiaohua/domain/hazards.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include "collision.hpp"
#include <cmath>

namespace io::xiaohua::domain::hazards {
namespace {
using collision::Box;
using collision::Point;
using collision::point;
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;

const Json& table(const Json& rules, std::string_view group) {
    return section(section(rules, "hazards"), group);
}

const Json& scene_for(const Json& rules, const Json& id) {
    const auto& scenes = section(rules, "scenes");
    const auto key = std::to_string(positive(id));
    if (!scenes.contains(key)) throw Error("UNKNOWN_SCENE");
    return scenes.at(key);
}

Box bounds(const Json& pool) {
    return {point(pool.at("min")), point(pool.at("max"))};
}

bool overlap(const Box& a, const Box& b) {
    for (std::size_t i = 0; i < 3; ++i)
        if (a.low[i] > b.high[i] || b.low[i] > a.high[i]) return false;
    return true;
}

int water_at(const Json& rules, int scene, const Point& pos) {
    for (const auto& [key, pool] : table(rules, "water").items())
        if (pool.at("sceneId") == scene && bounds(pool).intersects(pos, pos)) return identifier(key);
    return 0;
}

void check_pool(const Json& rules, const std::string& id, const Json& pool) {
    const auto& scene = scene_for(rules, pool.at("sceneId"));
    text(pool.at("name"), 64);
    number(pool.at("seconds"), 1, 600);
    number(pool.at("reviveSeconds"), 1, 60);
    const auto spawn = point(scene.at("spawn"));
    const auto safe = point(pool.at("revive"));
    const auto area = bounds(pool);
    const auto radius2 = collision::square(positive(scene.at("radius")));
    const auto step2 = collision::square(positive(scene.at("maxStep")));
    if (area.intersects(spawn, spawn) || collision::distance_squared(spawn, safe) > radius2)
        throw Error("INVALID_WATER_ZONE");

    // Bound every possible rescue segment, including its endpoints. Revival
    // then needs exactly one ordinary movement, even from the farthest corner.
    Box rescue = area;
    for (std::size_t i = 0; i < 3; ++i) {
        if (area.low[i] > area.high[i]) throw Error("INVALID_WATER_ZONE");
        rescue.low[i] = std::min(rescue.low[i], safe[i]);
        rescue.high[i] = std::max(rescue.high[i], safe[i]);
    }
    for (unsigned mask = 0; mask < 8; ++mask) {
        Point corner{};
        for (std::size_t i = 0; i < 3; ++i) corner[i] = (mask & (1U << i)) ? area.high[i] : area.low[i];
        if (collision::distance_squared(corner, spawn) > radius2) throw Error("OUTSIDE_SCENE");
        if (collision::distance_squared(corner, safe) > step2) throw Error("SCENE_STEP_TOO_LARGE");
    }
    const collision::Obstacles walls(scene);
    for (const auto& wall : walls.boxes())
        if (overlap(rescue, wall)) throw Error("SCENE_OBSTRUCTED");
    for (const auto& [key, other] : table(rules, "water").items()) {
        if (other.at("sceneId") != pool.at("sceneId")) continue;
        if (bounds(other).intersects(safe, safe) || (key != id && overlap(rescue, bounds(other))))
            throw Error("INVALID_WATER_ZONE");
    }
    const auto& facilities = section(rules, "facilities");
    for (const auto& chair : section(facilities, "chairs")) {
        if (chair.at("sceneId") != pool.at("sceneId")) continue;
        const auto p = point(chair.at("position"));
        if (area.intersects(p, p)) throw Error("INVALID_WATER_ZONE");
    }
    for (const auto& vehicle : section(facilities, "vehicles")) {
        if (vehicle.at("sceneId") != pool.at("sceneId")) continue;
        const auto& stops = vehicle.at("stations");
        for (std::size_t i = 1; i < stops.size(); ++i)
            if (area.intersects(point(stops.at(i - 1).at("position")), point(stops.at(i).at("position"))))
                throw Error("INVALID_WATER_ZONE");
    }
}

const Json& episode(const Json& state) {
    return section(section(state, "hazards"), "active");
}

int actor(const Json& state) {
    const auto& world = section(state, "world");
    if (!world.contains("activeAvatarId")) throw Error("EMPTY_ROSTER");
    const auto id = positive(world.at("activeAvatarId"));
    if (!section(world, "avatars").contains(std::to_string(id))) throw Error("AVATAR_NOT_OWNED");
    return id;
}

void available(const Json& state) {
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    const auto& data = section(state, "facilities");
    if (section(data, "chair").value("sitting", false) || section(data, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
}

void check_time(const Json& state, std::int64_t now) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& scene = section(state, "scene");
    if (number(scene.value("lastAt", Json(0)), 0, last_second) > now ||
        number(episode(state).value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
}

void verify(const Json& state, const Json& record) {
    const auto& location = section(state, "scene");
    if (location.at("sceneId") != record.at("sceneId") || location.at("position") != record.at("position") ||
        actor(state) != record.at("avatarId")) throw Error("INVALID_WATER_STATE");
}

void drown(Json& state, const Json& rules, std::int64_t now) {
    const auto& record = episode(state);
    if (record.empty()) throw Error("NOT_IN_WATER");
    if (record.at("phase") == "down") throw Error("AVATAR_DOWN");
    verify(state, record);
    const auto id = water_at(rules, positive(record.at("sceneId")), point(record.at("position")));
    if (!id) throw Error("NOT_IN_WATER");
    const auto deadline = number(record.at("deadline"), 1, last_second);
    if (now < deadline) throw Error("DROWN_TOO_EARLY");
    auto& down = state.at("hazards").at("active");
    down["phase"] = "down";
    down["downAt"] = deadline;
    down["reviveAt"] = deadline + number(record.at("reviveSeconds"), 1, 60);
    down["lastAt"] = now;
}

void recovery(Json& state, const Json& args, const Json& rules, std::int64_t now, bool admin,
              Signals& signals, bool animation) {
    const auto& record = episode(state);
    if (record.empty() || record.at("phase") != "down") throw Error("AVATAR_NOT_DOWN");
    verify(state, record);
    if (animation) {
        fields(args, {"avatarId"});
        if (positive(args.at("avatarId")) != record.at("avatarId")) throw Error("AVATAR_NOT_OWNED");
        if (record.contains("animationAt")) throw Error("ANIMATION_CONFIRMED");
        auto& down = state.at("hazards").at("active");
        down["animationAt"] = now;
        down["lastAt"] = now;
        return;
    }
    fields(args, {});
    if (!record.contains("animationAt")) throw Error("ANIMATION_REQUIRED");
    if (number(record.at("reviveAt"), 1, last_second) > now) throw Error("REVIVE_NOT_READY");
    // Re-evaluate the current rules. If the pool has been retired, the
    // current dry position is already safe and no displacement is needed.
    const auto pool = water_at(rules, positive(record.at("sceneId")), point(record.at("position")));
    if (pool) {
        const auto& target = table(rules, "water").at(std::to_string(pool)).at("revive");
        scenes::apply(state, "scene.move", {{"position", target}}, rules, now, admin, signals);
    }
    auto& data = state.at("hazards");
    data["lastRevive"] = {{"avatarId", record.at("avatarId")}, {"sceneId", record.at("sceneId")},
                          {"position", state.at("scene").at("position")}, {"at", now}};
    data.erase("active");
}

void exit_region(Json& state, const Json& args) {
    fields(args, {"sceneId", "pointId"});
    const auto& tracked = section(section(state, "hazards"), "region");
    const auto& scene = section(state, "scene");
    if (tracked.empty() || positive(args.at("sceneId")) != tracked.at("sceneId") ||
        positive(args.at("pointId")) != tracked.at("pointId") || scene.at("sceneId") != tracked.at("sceneId"))
        throw Error("WAYPOINT_REGION_REQUIRED");
    // Legacy world points may use fractional coordinates. Match the same
    // two-unit sphere used for discovery in the world domain.
    const auto player = point(scene.at("position"));
    double distance = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto delta = tracked.at("position").at(i).get<double>() - static_cast<double>(player[i]);
        distance += delta * delta;
    }
    if (!std::isfinite(distance) || distance <= 4) throw Error("WAYPOINT_REGION_INSIDE");
    state.at("hazards").erase("region");
}

void interact(Json& state, bool jump, const Json& args, const Json& rules,
              std::int64_t now, bool admin, Signals& signals) {
    if (jump) fields(args, {"pointId"});
    else fields(args, {"source", "entityId"});
    const auto& entries = table(rules, jump ? "jumps" : "triggers");
    const auto key = jump ? std::to_string(positive(args.at("pointId"))) : text(args.at("source"), 48);
    if (!entries.contains(key)) throw Error(jump ? "UNKNOWN_JUMP_POINT" : "UNKNOWN_GROUP_TRIGGER");
    const auto& spec = entries.at(key);
    if (!jump && positive(args.at("entityId")) != spec.at("entityId")) throw Error("UNKNOWN_GROUP_TRIGGER");
    if (section(state, "scene").value("sceneId", Json(0)) != spec.at("sceneId")) throw Error("WRONG_SCENE");
    scenes::apply(state, "scene.interact", {{"entityId", spec.at("entityId")}}, rules, now, admin, signals);
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "hazards");
    fields(config, {}, {"water", "jumps", "triggers"});
    const auto& water = section(config, "water");
    if (water.size() > 128) throw Error("TOO_MANY_WATER_ZONES");
    for (const auto& [key, pool] : water.items()) {
        identifier(key);
        fields(pool, {"sceneId", "name", "min", "max", "seconds", "revive", "reviveSeconds"});
        bounds(pool);
    }
    for (const auto& [key, pool] : water.items()) check_pool(rules, key, pool);
    for (const bool jump : {false, true}) {
        const auto& entries = table(rules, jump ? "jumps" : "triggers");
        if (entries.size() > 256) throw Error("TOO_MANY_SCENE_LINKS");
        for (const auto& [key, link] : entries.items()) {
            if (jump) identifier(key);
            else text(key, 48);
            fields(link, {"sceneId", "entityId"});
            const auto& scene = scene_for(rules, link.at("sceneId"));
            const auto& entity = section(scene.at("entities"), std::to_string(positive(link.at("entityId"))));
            if (entity.empty() || entity.at("kind") != (jump ? "gate" : "switch") ||
                entity.contains("options") || entity.contains("storyRole")) throw Error("INVALID_SCENE_LINK");
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "hazards");
}

bool active(const Json& state) {
    return !episode(state).empty();
}

void before(const Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    const auto& record = episode(state);
    const auto& water = table(rules, "water");
    if (record.empty() && water.empty()) return;
    const auto& scene = section(state, "scene");
    if (!scene.contains("sceneId")) return;
    const auto id = positive(scene.at("sceneId"));
    const auto pos = point(scene.at("position"));
    const auto wet = water_at(rules, id, pos);
    // Newly configured water may cover an old save. Let an existing fight
    // finish or a retired facility release its occupant before exposure starts.
    if (record.empty() && wet) {
        if (action == "facilities.stand" || action == "facilities.leave" || action == "facilities.dismiss") return;
        if (activity::battle_active(state) && !activity::starts_battle(action) &&
            (action.starts_with("combat.") || action.starts_with("tower.") ||
             action.starts_with("field.") || action.starts_with("trials.") || action.starts_with("challenge."))) return;
    }
    if (!record.empty() || wet) {
        check_time(state, now);
        if (action == "hazards.drown" || action == "hazards.animation" || action == "hazards.revive" ||
            action == "scene.tick") return;
        if (record.value("phase", "") == "down") throw Error("AVATAR_DOWN");
        if (action != "scene.move") throw Error("WATER_ACTIVE");
        if (wet && !record.empty() && now >= number(record.at("deadline"), 1, last_second))
            throw Error("DROWN_REQUIRED");
    }
    const Json* target = nullptr;
    if (action == "scene.move" && args.contains("position")) target = &args.at("position");
    if (action == "facilities.sit") {
        const auto& chair = section(section(state, "facilities"), "chair");
        if (chair.contains("position")) target = &chair.at("position");
    }
    if (!target) return;
    const auto next = point(*target);
    if (water_at(rules, id, next)) {
        available(state);
        actor(state);
    }
    for (const auto& pool : water) {
        if (pool.at("sceneId") != id) continue;
        const auto box = bounds(pool);
        if (box.intersects(pos, next) && !box.intersects(pos, pos) && !box.intersects(next, next))
            throw Error("WATER_CROSSING");
    }
}

void after(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    const auto& config = section(rules, "hazards");
    if (config.empty() && !state.contains("hazards")) return;
    const auto& scene = section(state, "scene");
    const auto& region = section(section(state, "hazards"), "region");
    if (!region.empty() && (action == "waypoint.teleport" || action == "home.enter" ||
                            scene.value("sceneId", Json(0)) != region.at("sceneId")))
        state.at("hazards").erase("region");
    if (action == "waypoint.discover" && !config.empty()) {
        const auto& world = rules.at("world").at("scenes").at(std::to_string(positive(args.at("sceneId"))));
        const auto& place = world.at("points").at(std::to_string(positive(args.at("pointId"))));
        state["hazards"]["region"] = {{"sceneId", args.at("sceneId")}, {"pointId", args.at("pointId")},
                                      {"position", place.at("position")}};
    }
    if (action != "scene.move" && action != "scene.tick") return;
    const auto& record = episode(state);
    if (record.value("phase", "") == "down") return;
    const auto id = water_at(rules, positive(scene.at("sceneId")), point(scene.at("position")));
    if (!id) {
        if (!record.empty()) state.at("hazards").erase("active");
        return;
    }
    available(state);
    const auto& pool = table(rules, "water").at(std::to_string(id));
    const auto duration = positive(pool.at("seconds"));
    const auto delay = positive(pool.at("reviveSeconds"));
    if (now > last_second - duration - delay) throw Error("INVALID_TIME");
    // Remaining submerged never refills air, including a move to a nearby
    // second pool. A shorter limit may reduce the remaining window.
    const auto entered = record.empty() ? now : number(record.at("enteredAt"), 0, now);
    const auto deadline = std::min(entered + duration, number(record.value("deadline", Json(last_second)), 1, last_second));
    const auto avatar = actor(state);
    state["hazards"]["active"] = {{"waterId", id}, {"sceneId", scene.at("sceneId")}, {"avatarId", avatar},
        {"phase", "water"}, {"position", scene.at("position")}, {"enteredAt", entered}, {"deadline", deadline},
        {"revive", pool.at("revive")}, {"reviveSeconds", delay}, {"lastAt", now}};
    if (deadline <= now) drown(state, rules, now);
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "hazards.drown" && action != "hazards.animation" && action != "hazards.revive" &&
        action != "hazards.exit" && action != "hazards.jump" && action != "hazards.trigger") return false;
    check_time(state, now);
    available(state);
    if (action == "hazards.drown") {
        fields(args, {});
        drown(state, rules, now);
    } else if (action == "hazards.animation" || action == "hazards.revive") {
        recovery(state, args, rules, now, admin, signals, action == "hazards.animation");
    } else {
        if (active(state)) throw Error("WATER_ACTIVE");
        if (action == "hazards.exit") exit_region(state, args);
        else interact(state, action == "hazards.jump", args, rules, now, admin, signals);
    }
    return true;
}
} // namespace io::xiaohua::domain::hazards
