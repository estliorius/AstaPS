#include <io/xiaohua/domain/scenes.hpp>
#include "collision.hpp"
#include "scene_hooks.hpp"
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <set>
#include <utility>

namespace io::xiaohua::domain::scenes {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
using collision::max_coordinate;
constexpr std::size_t max_scenes = 128;
constexpr std::size_t max_entities = 1024;
constexpr std::size_t max_flags = 1024;
constexpr std::size_t max_timers = 32;
constexpr std::size_t max_steps = 16;
constexpr std::size_t max_zones = 8;

std::string key(const Json& id) {
    return std::to_string(positive(id));
}

void position(const Json& point) {
    collision::point(point);
}

// Coordinates are integral. The maximum squared distance is 12 * 10^12.
bool near(const Json& a, const Json& b, const Json& limit) {
    std::int64_t distance = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto d = a[i].get<std::int64_t>() - b[i].get<std::int64_t>();
        distance += d * d;
    }
    const auto radius = number(limit, 1, max_coordinate);
    return distance <= radius * radius;
}

void check_point(const Json& scene, const Json& point) {
    position(point);
    if (!near(scene.at("spawn"), point, scene.at("radius"))) throw Error("OUTSIDE_SCENE");
}

void check_area(const Json& scene, const Json& area) {
    check_point(scene, area.at("position"));
    number(area.at("range"), 1, number(scene.at("radius")));
}

void check_state(const Json& entity, const Json& state) {
    const auto& states = entity.at("states");
    if (std::find(states.begin(), states.end(), state) == states.end()) throw Error("UNKNOWN_ENTITY_STATE");
}

void validate_quest(const Json& condition, const Json& quests) {
    fields(condition, {"questId", "status"});
    if (!quests.contains(key(condition.at("questId")))) throw Error("UNKNOWN_QUEST");
    const auto& status = condition.at("status");
    if (status != "unstarted" && status != "active" && status != "completed" && status != "claimed")
        throw Error("INVALID_SCENE_QUEST");
}

bool matches(const Json& condition, const Json& quests) {
    const auto found = quests.find(key(condition.at("questId")));
    const auto& status = condition.at("status");
    if (found == quests.end()) return status == "unstarted";
    if (!found->is_object()) throw Error("INVALID_SCENE_QUEST");
    if (status == "active") return !found->contains("completedAt");
    if (status == "claimed") return found->contains("claimedAt");
    return status == "completed" && found->contains("completedAt");
}

struct References {
    explicit References(const Json& rules) : quests(section(section(rules, "world"), "quests")) {}
    const Json& quests;
    std::set<std::int32_t> regions;
    std::set<std::int32_t> entities, timers, flags, required;
    std::size_t operations = 0;

    void prerequisites(const Json& definition) {
        if (definition.contains("requiresQuest")) validate_quest(definition.at("requiresQuest"), quests);
        if (!definition.contains("requiresFlags")) return;
        const auto& list = definition.at("requiresFlags");
        if (!list.is_array() || list.size() > 16) throw Error("INVALID_SCENE_FLAGS");
        std::set<std::int32_t> seen;
        for (const auto& id : list) {
            if (!seen.insert(positive(id)).second) throw Error("INVALID_SCENE_FLAGS");
        }
        required.insert(seen.begin(), seen.end());
    }

    void script(const Json& scene, const Json& steps, bool delayed = false, bool nested = false) {
        const auto before = operations;
        if (!steps.is_array() || steps.empty() || steps.size() > max_steps ||
            (operations += steps.size()) > 16384) throw Error("INVALID_SCENE_SCRIPT");
        for (const auto& step : steps) {
            if (!step.contains("op")) throw Error("INVALID_SCENE_OP");
            const auto& op = step.at("op");
            if (op == "flag") {
                fields(step, {"op", "flagId"});
                flags.insert(positive(step.at("flagId")));
                if (flags.size() > max_flags) throw Error("TOO_MANY_SCENE_FLAGS");
            } else if (op == "quest" && !nested) {
                fields(step, {"op", "condition", "then"}, {"else"});
                validate_quest(step.at("condition"), quests);
                script(scene, step.at("then"), delayed, true);
                if (step.contains("else")) script(scene, step.at("else"), delayed, true);
                if (operations - before > max_steps) throw Error("INVALID_SCENE_SCRIPT");
            } else if (op == "state" || op == "reset") {
                if (op == "state") fields(step, {"op", "entityId", "state"});
                else fields(step, {"op", "entityId"});
                const auto id = key(step.at("entityId"));
                const auto& table = scene.at("entities");
                if (!table.contains(id)) throw Error("UNKNOWN_SCENE_ENTITY");
                if (op == "state") check_state(table.at(id), step.at("state"));
            } else if (op == "after" && !delayed) {
                fields(step, {"op", "timerId"});
                if (!section(scene, "timers").contains(key(step.at("timerId"))))
                    throw Error("UNKNOWN_SCENE_TIMER");
            } else {
                throw Error("INVALID_SCENE_OP");
            }
        }
    }
};

void validate_entity(const Json& scenes, const std::string& scene_id, const Json& entity,
                     const Json& rules, References& refs) {
    fields(entity, {"name", "kind", "position", "range", "initialState", "states"},
           {"once", "cooldownSeconds", "requiresFlags", "requiresQuest", "requiresState", "onInteract",
            "rewards", "destination", "options", "storyRole"});
    text(entity.at("name"), 64);
    check_area(scenes.at(scene_id), entity);
    const auto& states = entity.at("states");
    if (!states.is_array() || states.empty() || states.size() > 16) throw Error("INVALID_ENTITY_STATES");
    std::set<std::string> unique;
    for (const auto& state : states) {
        if (!unique.insert(text(state, 32)).second) throw Error("INVALID_ENTITY_STATES");
    }
    check_state(entity, entity.at("initialState"));
    if (entity.contains("requiresState")) check_state(entity, entity.at("requiresState"));
    refs.prerequisites(entity);

    const auto& kind = entity.at("kind");
    if (kind != "switch" && kind != "chest" && kind != "gate" && kind != "npc")
        throw Error("INVALID_ENTITY_KIND");
    if (entity.contains("options") && kind != "switch" && kind != "npc") throw Error("INVALID_SCENE_OPTIONS");
    const bool once = entity.contains("once");
    if (once == entity.contains("cooldownSeconds") || (once && entity.at("once") != true))
        throw Error("INVALID_ENTITY_COOLDOWN");
    if (!once) number(entity.at("cooldownSeconds"), 1, 86400);
    if ((kind == "chest") != entity.contains("rewards") || (kind == "chest" && !once))
        throw Error("INVALID_CHEST");
    if (kind == "chest") economy::validate_bundle(entity.at("rewards"), rules);
    if ((kind == "gate") != entity.contains("destination")) throw Error("INVALID_GATE");
    if (kind == "gate") {
        const auto destination = key(entity.at("destination"));
        if (destination == scene_id || !scenes.contains(destination)) throw Error("INVALID_GATE");
    }
}

// A temporary actor can only be instantiated during the one stage that
// consumes its interaction. Binding the stage to the actual signal prevents
// a configuration in which the actor is hidden until after it is needed.
void validate_role(const Json& entity, const std::string& entity_id, const Json& rules) {
    if (!entity.contains("storyRole")) return;
    const auto& role = entity.at("storyRole");
    fields(role, {"storyId", "stageId"});
    const auto& story = section(section(rules, "stories"), key(role.at("storyId")));
    const auto& stage = section(section(story, "stages"), key(role.at("stageId")));
    const auto& kind = entity.at("kind");
    if ((kind != "npc" && kind != "switch") || !entity.contains("once") ||
        stage.value("type", "") != "objective" || stage.value("signal", "") != "scene.interact" ||
        !stage.contains("id") || key(stage.at("id")) != entity_id || !stage.contains("target") ||
        stage.at("target") != 1 || stage.value("retroactive", false))
        throw Error("ACTOR_MISMATCH");
}

void validate_scene(const Json& scenes, const std::string& id, const Json& rules, References& refs) {
    identifier(id);
    const auto& scene = scenes.at(id);
    fields(scene, {"name", "spawn", "radius", "maxStep", "entities"},
           {"requiresFlags", "gateOnly", "zones", "timers", "onEnter", "onWin", "onClear", "onFieldClear",
            "onReaction", "onCoop", "onRaid", "onDeal", "onDevice", "onArrive", "onCourse", "onSculpture", "onFireworks", "obstacles", "navVersion"});
    text(scene.at("name"), 64);
    const collision::Obstacles obstacles(scene);
    obstacles.require_free(scene.at("spawn"));
    if (scene.contains("navVersion")) positive(scene.at("navVersion"));
    number(scene.at("maxStep"), 1, number(scene.at("radius"), 1, max_coordinate));
    refs.prerequisites(scene);
    if (scene.contains("gateOnly") && !scene.at("gateOnly").is_boolean()) throw Error("INVALID_GATE");

    // Validate every local state declaration before resolving forward references.
    const auto& entities = section(scene, "entities");
    if (entities.size() + refs.entities.size() > max_entities) throw Error("TOO_MANY_SCENE_ENTITIES");
    for (const auto& [entity_id, entity] : entities.items()) {
        if (!refs.entities.insert(identifier(entity_id)).second) throw Error("DUPLICATE_SCENE_ENTITY");
        validate_entity(scenes, id, entity, rules, refs);
        validate_role(entity, entity_id, rules);
        obstacles.require_free(entity.at("position"));
    }
    for (const auto& entity : entities) {
        if (entity.contains("onInteract")) refs.script(scene, entity.at("onInteract"));
        if (!entity.contains("options")) continue;
        const auto& options = section(entity, "options");
        if (options.empty() || options.size() > 8) throw Error("INVALID_SCENE_OPTIONS");
        for (const auto& [option_id, option] : options.items()) {
            identifier(option_id);
            fields(option, {"name", "steps"}, {"requiresFlags", "requiresQuest", "requiresState"});
            text(option.at("name"), 64);
            refs.prerequisites(option);
            if (option.contains("requiresState")) check_state(entity, option.at("requiresState"));
            refs.script(scene, option.at("steps"));
        }
    }
    if (scene.contains("onEnter")) refs.script(scene, scene.at("onEnter"));
    if (scene.contains("zones")) {
        const auto& zones = scene.at("zones");
        if (!zones.is_array() || zones.size() > max_zones) throw Error("INVALID_SCENE_ZONES");
        for (const auto& zone : zones) {
            fields(zone, {"position", "range", "onEnter"}, {"onLeave", "regionId", "target", "onComplete"});
            check_area(scene, zone);
            obstacles.require_free(zone.at("position"));
            refs.script(scene, zone.at("onEnter"));
            if (zone.contains("onLeave")) refs.script(scene, zone.at("onLeave"));
            if (zone.contains("regionId")) {
                if (!refs.regions.insert(positive(zone.at("regionId"))).second || !zone.contains("target"))
                    throw Error("INVALID_SCENE_REGION");
                number(zone.at("target"), 1, 100);
                if (zone.contains("onComplete")) refs.script(scene, zone.at("onComplete"));
            } else if (zone.contains("target") || zone.contains("onComplete")) throw Error("INVALID_SCENE_REGION");
        }
    }
    for (const auto& [timer_id, timer] : section(scene, "timers").items()) {
        if (!refs.timers.insert(identifier(timer_id)).second || refs.timers.size() > max_timers)
            throw Error("INVALID_SCENE_TIMERS");
        fields(timer, {"delaySeconds", "steps"});
        number(timer.at("delaySeconds"), 1, 86400);
        refs.script(scene, timer.at("steps"), true);
    }
    for (const auto& hook : hooks) {
        const auto& handlers = section(scene, hook.name);
        if (handlers.empty()) continue;
        const auto& source_table = section(rules, hook.section);
        const auto& sources = hook.table ? section(source_table, hook.table) : source_table;
        for (const auto& [source, steps] : handlers.items()) {
            identifier(source);
            if (!sources.contains(source)) throw Error("UNKNOWN_EVENT_SOURCE");
            const auto& spec = sources.at(source);
            if (hook.signal == "raid.perfect" && !spec.contains("raid")) throw Error("UNKNOWN_EVENT_SOURCE");
            if (hook.signal == "dungeon.coop" && !spec.contains("coop")) throw Error("UNKNOWN_EVENT_SOURCE");
            if (hook.signal == "transit.arrive") {
                bool found = false;
                const auto& lines = section(source_table, "tracks");
                const auto& layers = section(source_table, "layers");
                for (const auto& line : lines) {
                    const auto& stops = line.at("stations");
                    if (std::find(stops.begin(), stops.end(), identifier(source)) == stops.end()) continue;
                    const auto& layer = section(layers, key(line.at("layerId")));
                    if (layer.contains("sceneId") && key(layer.at("sceneId")) == id) found = true;
                }
                if (!found) throw Error("WRONG_EVENT_SCENE");
            }
            const bool local = hook.signal == "field.react" || hook.signal == "bargain.complete" ||
                               hook.signal == "device.activate" || hook.signal == "sculpture.build" ||
                               hook.signal == "fireworks.launch";
            if (local && (!spec.contains("sceneId") || key(spec.at("sceneId")) != id))
                throw Error("WRONG_EVENT_SCENE");
            refs.script(scene, steps);
        }
    }
}

void validate_record(const Json& record, std::int64_t now) {
    fields(record, {"sceneId", "position", "lastAt", "flags", "entities", "timers"}, {"visited", "regions"});
    positive(record.at("sceneId"));
    position(record.at("position"));
    const auto last = number(record.at("lastAt"), 0, last_second);
    if (last > now) throw Error("CLOCK_ROLLBACK");
    const auto& regions = section(record, "regions");
    if (regions.size() > max_scenes * max_zones) throw Error("INVALID_SCENE_STATE");
    for (const auto& [id, progress] : regions.items()) {
        identifier(id);
        fields(progress, {"visits", "inside"}, {"completedAt"});
        number(progress.at("visits"), 1, 100);
        if (!progress.at("inside").is_boolean()) throw Error("INVALID_SCENE_STATE");
        if (progress.contains("completedAt")) number(progress.at("completedAt"), 0, last);
    }
    const auto& visited = section(record, "visited");
    if (visited.size() > max_scenes) throw Error("INVALID_SCENE_STATE");
    for (const auto& [id, seen] : visited.items()) {
        identifier(id);
        if (seen != true) throw Error("INVALID_SCENE_STATE");
    }
    const auto& flags = section(record, "flags");
    const auto& entities = section(record, "entities");
    const auto& timers = section(record, "timers");
    if (flags.size() > max_flags || entities.size() > max_entities || timers.size() > max_timers)
        throw Error("INVALID_SCENE_STATE");
    for (const auto& [id, flag] : flags.items()) {
        identifier(id);
        if (flag != true) throw Error("INVALID_SCENE_STATE");
    }
    for (const auto& [id, entry] : entities.items()) {
        identifier(id);
        fields(entry, {}, {"state", "usedAt", "readyAt", "optionId", "spawnedAt"});
        if (entry.contains("spawnedAt")) number(entry.at("spawnedAt"), 0, last);
        if (entry.contains("optionId")) positive(entry.at("optionId"));
        if (entry.contains("state")) text(entry.at("state"), 32);
        if (entry.contains("usedAt")) number(entry.at("usedAt"), 0, last);
        if (entry.contains("readyAt")) {
            if (!entry.contains("usedAt")) throw Error("INVALID_SCENE_STATE");
            const auto duration = number(entry.at("readyAt"), 1, last_second) - number(entry.at("usedAt"), 0, last);
            if (duration < 1 || duration > 86400) throw Error("INVALID_SCENE_STATE");
        }
    }
    for (const auto& [id, timer] : timers.items()) {
        identifier(id);
        fields(timer, {"sceneId", "dueAt"});
        positive(timer.at("sceneId"));
        number(timer.at("dueAt"), 1, last_second);
    }
}

Json& entry(Json& table, const std::string& id, std::size_t limit) {
    if (!table.contains(id)) {
        if (table.size() >= limit) throw Error("SCENE_HISTORY_FULL");
        table[id] = Json::object();
    }
    return table.at(id);
}

// Keep the candidate scene and emitted signals private until interaction gates,
// timer execution and the inventory grant have all succeeded.
struct Engine {
    const Json& scenes;
    const Json& quests;
    const Json& stories;
    std::int64_t now;
    Json record;
    Signals signals;
    const Json* rewards = nullptr;

    Engine(const Json& state, const Json& rules, std::int64_t time, bool advance = true)
        : scenes(section(rules, "scenes")), quests(section(section(state, "world"), "quests")),
          stories(section(state, "stories")), now(time), record(section(state, "scene")) {
        if (now < 0 || now > last_second) throw Error("INVALID_TIME");
        if (state.contains("scene")) {
            validate_record(record, now);
            if (!record.contains("visited")) record["visited"] = {{key(record.at("sceneId")), true}};
            if (advance) settle();
        } else {
            record = {{"flags", Json::object()}, {"entities", Json::object()},
                      {"timers", Json::object()}, {"visited", Json::object()}};
        }
    }

    void commit(Json& state, const Json& rules, Signals& output) {
        if (rewards) economy::grant(state, *rewards, rules);
        record["lastAt"] = now;
        state["scene"] = std::move(record);
        output.insert(output.end(), signals.begin(), signals.end());
    }

    std::int64_t deadline(const Json& seconds) const {
        const auto delay = number(seconds, 1, 86400);
        if (now > last_second - delay) throw Error("INVALID_TIME");
        return now + delay;
    }

    void script(const Json& steps) {
        for (const auto& step : steps) {
            const auto& op = step.at("op");
            if (op == "flag") {
                const auto id = positive(step.at("flagId"));
                auto& flags = record.at("flags");
                if (flags.contains(std::to_string(id))) continue;
                entry(flags, std::to_string(id), max_flags) = true;
                signals.push_back({"scene.flag", id});
            } else if (op == "quest") {
                if (matches(step.at("condition"), quests)) script(step.at("then"));
                else if (step.contains("else")) script(step.at("else"));
            } else if (op == "reset") {
                // Clear appearance only. Never clear a usage, reward or cooldown record.
                auto& entries = record.at("entities");
                const auto id = key(step.at("entityId"));
                if (entries.contains(id)) entries.at(id).erase("state");
            } else if (op == "state") {
                entry(record.at("entities"), key(step.at("entityId")), max_entities)["state"] = step.at("state");
            } else if (op == "after") {
                const auto id = key(step.at("timerId"));
                auto& timers = record.at("timers");
                if (timers.contains(id)) continue; // Keep the first deadline.
                const auto& scene_id = record.at("sceneId");
                const auto& timer = scenes.at(key(scene_id)).at("timers").at(id);
                entry(timers, id, max_timers) = {{"sceneId", scene_id}, {"dueAt", deadline(timer.at("delaySeconds"))}};
            }
        }
    }

    void settle() {
        auto& timers = record.at("timers");
        std::vector<std::pair<std::int64_t, std::int32_t>> due;
        for (const auto& [id, timer] : timers.items()) {
            const auto deadline = number(timer.at("dueAt"), 1, last_second);
            if (deadline <= now) due.emplace_back(deadline, identifier(id));
        }
        // Map order is lexicographic. Break ties by numeric timer ID instead.
        std::sort(due.begin(), due.end());
        for (const auto& item : due) {
            const auto id = std::to_string(item.second);
            const auto& table = section(section(scenes, key(timers.at(id).at("sceneId"))), "timers");
            if (table.contains(id)) script(table.at(id).at("steps"));
            timers.erase(id);
        }
    }

    void check_flags(const Json& definition) const {
        if (definition.contains("requiresQuest") && !matches(definition.at("requiresQuest"), quests))
            throw Error("SCENE_QUEST_REQUIRED");
        if (!definition.contains("requiresFlags")) return;
        for (const auto& id : definition.at("requiresFlags")) {
            if (!record.at("flags").contains(key(id))) throw Error("SCENE_LOCKED");
        }
    }

    void zones(const Json& scene, const Json* before, const Json* after) {
        if (!scene.contains("zones")) return;
        for (const auto& zone : scene.at("zones")) {
            const auto inside = [&](const Json* point) {
                return point && near(*point, zone.at("position"), zone.at("range"));
            };
            const bool entered = inside(after);
            if (inside(before) == entered) continue;
            if (entered) script(zone.at("onEnter"));
            else if (zone.contains("onLeave")) script(zone.at("onLeave"));
            if (!zone.contains("regionId")) continue;
            if (!record.contains("regions")) record["regions"] = Json::object();
            auto& regions = record.at("regions");
            const auto id = key(zone.at("regionId"));
            if (!entered && !regions.contains(id)) continue;
            auto& progress = entry(regions, id, max_scenes * max_zones);
            progress["inside"] = entered;
            if (!entered || progress.contains("completedAt")) continue;
            const auto count = progress.value("visits", 0) + 1;
            const auto target = positive(zone.at("target"));
            progress["visits"] = std::min(count, target);
            if (count >= target) {
                progress["completedAt"] = now;
                if (zone.contains("onComplete")) script(zone.at("onComplete"));
            }
        }
    }

    void enter(const Json& id, bool gate) {
        const auto scene_id = positive(id);
        if (!scenes.contains(key(id))) throw Error("UNKNOWN_SCENE");
        const auto& scene = scenes.at(key(id));
        if (!gate && scene.value("gateOnly", false)) throw Error("GATE_REQUIRED");
        if (record.contains("sceneId") && record.at("sceneId") == id) throw Error("ALREADY_IN_SCENE");
        check_flags(scene);
        if (record.contains("sceneId") && scenes.contains(key(record.at("sceneId"))))
            zones(current(), &record.at("position"), nullptr);
        entry(record.at("visited"), key(id), max_scenes) = true;
        record["sceneId"] = scene_id;
        signals.push_back({"scene.enter", scene_id});
        if (scene.contains("onEnter")) script(scene.at("onEnter"));
        zones(scene, nullptr, &scene.at("spawn"));
        record["position"] = scene.at("spawn");
    }

    const Json& current() const {
        if (!record.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
        const auto id = key(record.at("sceneId"));
        if (!scenes.contains(id)) throw Error("UNKNOWN_SCENE");
        return scenes.at(id);
    }

    void move(const Json& target) {
        const auto& scene = current();
        check_point(scene, target);
        if (!near(record.at("position"), target, scene.at("maxStep"))) throw Error("SCENE_STEP_TOO_LARGE");
        if (scene.contains("obstacles") && collision::Obstacles(scene).blocked(
                collision::point(record.at("position")), collision::point(target))) throw Error("SCENE_OBSTRUCTED");
        zones(scene, &record.at("position"), &target);
        record["position"] = target;
    }

    void require_actor_stage(const Json& role, const Json& id) const {
        const auto& progress = section(stories, key(role.at("storyId")));
        if (!progress.contains("stageId") || progress.at("stageId") != role.at("stageId") ||
            progress.contains("completedAt")) throw Error("ACTOR_STAGE_REQUIRED");
        // Starting a story freezes the script. A changed rule set cannot
        // silently turn a previously saved objective into another actor.
        const auto& steps = section(section(progress, "script"), "stages");
        const auto& step = section(steps, key(role.at("stageId")));
        if (step.value("signal", "") != "scene.interact" || !step.contains("id") || step.at("id") != id)
            throw Error("ACTOR_MISMATCH");
    }

    const Json& resolve(const Json& id) const {
        const auto& table = current().at("entities");
        const auto entity_id = key(id);
        if (!table.contains(entity_id)) throw Error("UNKNOWN_SCENE_ENTITY");
        const auto& entity = table.at(entity_id);
        if (entity.contains("storyRole")) require_actor_stage(entity.at("storyRole"), id);
        return entity;
    }

    void require_reach(const Json& entity) const {
        const auto& scene = current();
        if (!near(record.at("position"), entity.at("position"), entity.at("range"))) throw Error("ENTITY_TOO_FAR");
        if (scene.contains("obstacles") && collision::Obstacles(scene).blocked(
                collision::point(record.at("position")), collision::point(entity.at("position"))))
            throw Error("SCENE_OBSTRUCTED");
        check_flags(entity);
    }

    void actor(const Json& args, bool spawn) {
        const auto& id = args.at("entityId");
        const auto& entity = resolve(id);
        const auto& role = section(entity, "storyRole");
        if (role.empty() || role.at("storyId") != positive(args.at("storyId")) ||
            role.at("stageId") != positive(args.at("stageId"))) throw Error("ACTOR_MISMATCH");
        auto& history = entry(record.at("entities"), key(id), max_entities);
        if (!spawn) {
            if (!history.erase("spawnedAt")) throw Error("ACTOR_NOT_SPAWNED");
            return;
        }
        if (history.contains("usedAt")) throw Error("ENTITY_ALREADY_USED");
        if (history.contains("spawnedAt")) throw Error("ACTOR_ALREADY_SPAWNED");
        require_reach(entity);
        history["spawnedAt"] = now;
    }

    void interact(const Json& id, const Json* choice = nullptr) {
        const auto& entity = resolve(id);
        const auto entity_id = key(id);
        require_reach(entity);
        auto& history = entry(record.at("entities"), entity_id, max_entities);
        if (entity.contains("storyRole") && !history.erase("spawnedAt")) throw Error("ACTOR_NOT_SPAWNED");
        if (history.contains("usedAt") && entity.contains("once")) throw Error("ENTITY_ALREADY_USED");
        if (history.contains("readyAt") && number(history.at("readyAt"), 1, last_second) > now)
            throw Error("ENTITY_COOLDOWN");
        const auto& status = history.contains("state") ? history.at("state") : entity.at("initialState");
        if (entity.contains("requiresState") && status != entity.at("requiresState")) throw Error("ENTITY_LOCKED");

        const auto& options = section(entity, "options");
        if (!choice && !options.empty()) throw Error("SCENE_OPTION_REQUIRED");
        if (choice) {
            const auto option_id = key(*choice);
            if (!options.contains(option_id)) throw Error("UNKNOWN_SCENE_OPTION");
            const auto& option = options.at(option_id);
            check_flags(option);
            if (option.contains("requiresState") && option.at("requiresState") != status) throw Error("ENTITY_LOCKED");
            history["optionId"] = *choice;
        }
        history["usedAt"] = now;
        if (entity.contains("cooldownSeconds")) history["readyAt"] = deadline(entity.at("cooldownSeconds"));
        signals.push_back({"scene.interact", positive(id)});
        if (entity.contains("onInteract")) script(entity.at("onInteract"));
        if (choice) script(options.at(key(*choice)).at("steps"));
        if (entity.contains("rewards")) rewards = &entity.at("rewards");
        if (entity.contains("destination")) enter(entity.at("destination"), true);
    }
};
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& scenes = section(rules, "scenes");
    if (scenes.size() > max_scenes) throw Error("TOO_MANY_SCENES");
    References refs(rules);
    for (const auto& [id, scene] : scenes.items()) validate_scene(scenes, id, rules, refs);
    for (auto id : refs.required) {
        if (!refs.flags.contains(id)) throw Error("UNKNOWN_SCENE_FLAG");
    }
    // A cycle of gate-only destinations must have a path from a public entrance.
    std::set<std::string> reachable;
    std::vector<std::string> pending;
    for (const auto& [id, scene] : scenes.items()) {
        if (!scene.value("gateOnly", false)) pending.push_back(id);
    }
    while (!pending.empty()) {
        auto id = pending.back();
        pending.pop_back();
        if (!reachable.insert(id).second) continue;
        for (const auto& entity : scenes.at(id).at("entities")) {
            if (entity.contains("destination")) pending.push_back(key(entity.at("destination")));
        }
    }
    if (reachable.size() != scenes.size()) throw Error("UNREACHABLE_SCENE");
}

Json visible(const Json& state, const Json& catalog) {
    const auto& record = section(state, "scene");
    if (!record.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    const auto now = number(record.at("lastAt"), 0, last_second);
    const Engine engine(state, catalog, now, false);
    const auto& scene = engine.current();
    const auto& history = section(record, "entities");
    const auto here = collision::point(record.at("position"));
    const collision::Obstacles walls(scene);
    const bool occupied = section(section(state, "facilities"), "chair").value("sitting", false) ||
        section(section(state, "facilities"), "vehicle").value("aboard", false) ||
        section(state, "hazards").contains("active") || section(state, "trials").contains("active");
    Json rows = Json::array();
    for (const auto& [key, entity] : section(scene, "entities").items()) {
        const auto id = identifier(key);
        const auto& saved = section(history, key);
        if (entity.contains("storyRole")) {
            if (!saved.contains("spawnedAt")) continue;
            try { engine.require_actor_stage(entity.at("storyRole"), id); }
            catch (const Error& e) {
                const std::string_view code = e.what();
                if (code == "ACTOR_STAGE_REQUIRED" || code == "ACTOR_MISMATCH") continue;
                throw;
            }
        }
        const auto& label = saved.contains("state") ? saved.at("state") : entity.at("initialState");
        const auto& states = entity.at("states");
        const auto found = std::find(states.begin(), states.end(), label);
        if (found == states.end()) throw Error("INVALID_SCENE_STATE");
        bool available = !occupied && !(saved.contains("usedAt") && entity.contains("once")) &&
            (!saved.contains("readyAt") || number(saved.at("readyAt"), 0, last_second) <= now) &&
            (!entity.contains("requiresState") || entity.at("requiresState") == label) &&
            near(record.at("position"), entity.at("position"), entity.at("range")) &&
            !walls.blocked(here, collision::point(entity.at("position")));
        if (available) {
            try { engine.check_flags(entity); }
            catch (const Error& e) {
                const std::string_view code = e.what();
                if (code != "SCENE_QUEST_REQUIRED" && code != "SCENE_LOCKED") throw;
                available = false;
            }
        }
        rows.push_back({{"id", id}, {"name", entity.at("name")}, {"kind", entity.at("kind")},
                        {"position", entity.at("position")}, {"state", std::distance(states.begin(), found) + 1},
                        {"available", available}});
    }
    return rows;
}

Json catalog(const Json& rules) {
    auto scenes = section(rules, "scenes");
    for (auto& scene : scenes) {
        for (const auto* field : {"onEnter", "timers"}) scene.erase(field);
        for (const auto& hook : hooks) scene.erase(hook.name);
        if (scene.contains("zones")) {
            for (auto& zone : scene.at("zones")) {
                for (const auto* event : {"onEnter", "onLeave", "onComplete"}) zone.erase(event);
            }
        }
        for (auto& entity : scene.at("entities")) {
            if (entity.contains("options")) {
                for (auto& option : entity.at("options")) option.erase("steps");
            }
            entity.erase("onInteract");
            entity.erase("rewards");
        }
    }
    return scenes;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "scene.enter" && action != "scene.move" && action != "scene.interact" &&
        action != "scene.choose" && action != "scene.tick" && action != "scene.spawn" && action != "scene.despawn")
        return false;
    Engine engine(state, rules, now);
    if (action == "scene.enter") {
        fields(args, {"sceneId"});
        engine.enter(args.at("sceneId"), false);
    } else if (action == "scene.move") {
        fields(args, {"position"});
        engine.move(args.at("position"));
    } else if (action == "scene.spawn" || action == "scene.despawn") {
        fields(args, {"entityId", "storyId", "stageId"});
        engine.actor(args, action == "scene.spawn");
    } else if (action == "scene.interact") {
        fields(args, {"entityId"});
        engine.interact(args.at("entityId"));
    } else if (action == "scene.choose") {
        fields(args, {"entityId", "optionId"});
        engine.interact(args.at("entityId"), &args.at("optionId"));
    } else {
        fields(args, {});
        engine.current();
    }
    if (admin) engine.signals.clear();
    engine.commit(state, rules, signals);
    return true;
}

void react(Json& state, const Signal& event, const Json& rules, std::int64_t now, Signals& signals) {
    if (!state.contains("scene")) return;
    const auto hook = std::ranges::find(hooks, event.type, &Hook::signal);
    if (hook == std::end(hooks)) return;
    const auto& record = section(state, "scene");
    if (!record.contains("sceneId")) throw Error("INVALID_SCENE_STATE");
    const auto& scene = section(section(rules, "scenes"), key(record.at("sceneId")));
    const auto& handlers = section(scene, hook->name);
    const auto it = handlers.find(std::to_string(event.id));
    if (it == handlers.end()) return;
    Engine engine(state, rules, now);
    engine.script(*it);
    engine.commit(state, rules, signals);
}

} // namespace io::xiaohua::domain::scenes
