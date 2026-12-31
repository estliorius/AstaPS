#include "example_rules.hpp"
#include <io/xiaohua/domain/hazards.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/world.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"scenes.json", "world.json", "facilities.json", "hazards.json"});
    domain::hazards::validate(empty);
    domain::world::validate(rules);
    domain::scenes::validate(rules);
    domain::hazards::validate(rules);
    auto invalid = [&](const Json& bad, string_view code) {
        try {
            domain::hazards::validate(bad);
            require(false);
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
        }
    };
    auto bad = rules;
    bad["hazards"]["water"]["51"]["revive"] = {0, 0, -3};
    invalid(bad, "INVALID_WATER_ZONE");
    bad = rules;
    bad["hazards"]["triggers"]["intake"]["entityId"] = 12;
    invalid(bad, "INVALID_SCENE_LINK");
    bad = rules;
    bad["scenes"]["1"]["obstacles"] = Json::parse(R"([{"min":[0,0,-1],"max":[0,0,-1]}])");
    invalid(bad, "SCENE_OBSTRUCTED");
    bad = rules;
    bad["facilities"]["vehicles"]["81"]["stations"][1]["position"] = {0, 0, -3};
    invalid(bad, "INVALID_WATER_ZONE");
    bad = rules;
    bad["hazards"]["water"]["51"]["revive"] = {0, 0, 1};
    invalid(bad, "SCENE_STEP_TOO_LARGE");

    Json state{{"inventory", empty}};
    std::int64_t now = 100;
    domain::Signals events;
    auto run = [&](string_view name, const Json& args = empty) {
        domain::Signals signals;
        domain::hazards::before(state, name, args, rules, now);
        if (!domain::hazards::apply(state, name, args, rules, now, false, signals) &&
            !domain::scenes::apply(state, name, args, rules, now, false, signals))
            require(domain::world::apply(state, name, args, rules, now, name == "avatar.grant"));
        domain::hazards::after(state, name, args, rules, now);
        events = signals;
    };
    auto denied = [&](string_view name, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(name, args);
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            require(state == before, at);
            return;
        }
        require(false, at);
    };
    const Json water{{"position", {0, 0, -3}}}, origin{{"position", {0, 0, 0}}};
    const Json point{{"sceneId", 1}, {"pointId", 1}}, actor{{"avatarId", 7}};
    const Json gate{{"pointId", 61}}, lever{{"source", "intake"}, {"entityId", 11}};
    run("scene.enter", {{"sceneId", 1}});
    denied("hazards.drown", empty, "NOT_IN_WATER");
    denied("scene.move", water, "EMPTY_ROSTER");
    run("avatar.grant", actor);
    run("waypoint.discover", point);
    denied("hazards.exit", point, "WAYPOINT_REGION_INSIDE");
    run("scene.move", {{"position", {-2, 0, -2}}});
    run("hazards.exit", point);
    require(state.at("world").at("scenes").at("1").at("points").contains("1"));
    denied("hazards.exit", point, "WAYPOINT_REGION_REQUIRED");
    denied("scene.move", {{"position", {2, 0, -2}}}, "WATER_CROSSING");
    run("scene.move", origin);
    state["combat"]["active"] = empty;
    denied("scene.move", water, "BATTLE_IN_PROGRESS");
    state.erase("combat");
    state["facilities"]["vehicle"]["aboard"] = true;
    denied("scene.move", water, "FACILITY_OCCUPIED");
    state.erase("facilities");

    run("scene.move", water);
    now += 2;
    run("scene.move", {{"position", {0, 0, -2}}});
    require(state.at("hazards").at("active").at("deadline") == 108);
    now = 107;
    denied("hazards.drown", empty, "DROWN_TOO_EARLY");
    for (auto name : {"team.switch", "waypoint.teleport", "combat.start", "facilities.sit",
                      "facilities.board", "scene.interact", "hazards.jump", "field.start"})
        denied(name, empty, "WATER_ACTIVE");
    run("scene.move", origin);
    require(!domain::hazards::active(state));

    now = 200;
    run("scene.move", water);
    now = 208;
    denied("scene.move", origin, "DROWN_REQUIRED");
    run("hazards.drown");
    denied("scene.move", origin, "AVATAR_DOWN");
    denied("hazards.drown", empty, "AVATAR_DOWN");
    denied("hazards.revive", empty, "ANIMATION_REQUIRED");
    denied("hazards.animation", {{"avatarId", 8}}, "AVATAR_NOT_OWNED");
    run("hazards.animation", actor);
    denied("hazards.animation", actor, "ANIMATION_CONFIRMED");
    denied("hazards.revive", empty, "REVIVE_NOT_READY");
    --now;
    denied("hazards.revive", empty, "CLOCK_ROLLBACK");
    now = 211;
    denied("hazards.revive", origin, "INVALID_FIELDS");
    run("hazards.revive");
    require(!domain::hazards::active(state) && state.at("scene").at("position") == Json::array({0, 0, -1}));
    denied("hazards.revive", empty, "AVATAR_NOT_DOWN");

    run("scene.move", water);
    now += 11;
    run("scene.tick");
    require(state.at("hazards").at("active").at("phase") == "down");
    run("hazards.animation", actor);
    auto config = rules.at("hazards");
    rules.erase("hazards");
    run("hazards.revive");
    require(!domain::hazards::active(state));
    run("scene.move", origin);
    rules["hazards"] = config;
    auto old = state;
    old["scene"]["position"] = water.at("position");
    old["combat"]["active"] = empty;
    domain::hazards::before(old, "combat.turn", empty, rules, now);
    domain::hazards::before(old, "facilities.stand", empty, rules, now);
    denied("hazards.jump", gate, "ENTITY_TOO_FAR");
    denied("hazards.trigger", {{"source", "intake"}, {"entityId", 12}}, "UNKNOWN_GROUP_TRIGGER");
    run("hazards.trigger", lever);
    denied("hazards.trigger", lever, "ENTITY_ALREADY_USED");
    now += 3;
    run("scene.move", {{"position", {4, 0, 0}}});
    run("scene.interact", {{"entityId", 12}});
    run("scene.move", {{"position", {7, 0, 0}}});
    run("hazards.jump", gate);
    require(state.at("scene").at("sceneId") == 2);
    require(std::any_of(events.begin(), events.end(), [](const auto& e) { return e.type == "scene.enter" && e.id == 2; }));
    denied("hazards.jump", gate, "WRONG_SCENE");
}
