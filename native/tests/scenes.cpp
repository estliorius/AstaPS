#include <io/xiaohua/domain/scenes.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Scene assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(std::string_view code, F&& action, std::source_location at = std::source_location::current()) {
    try {
        action();
    } catch (const Error& error) {
        if (error.what() == code) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json sample() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/scenes.json");
    require(file.good());
    auto rules = Json::parse(file);
    scenes::validate(rules);
    return rules;
}

const Json empty = Json::object();
const Json enter{{"sceneId", 1}};
const Json wheel{{"entityId", 11}};
const Json chest{{"entityId", 12}};
const Json gate{{"entityId", 13}};
const Json chest_point{{"position", {4, 0, 0}}};

struct Player {
    Json rules = sample();
    Json state = {{"inventory", empty}};
    Signals signals;
    std::int64_t now = 100;

    void run(std::string_view action, const Json& args, bool admin = false) {
        signals.clear();
        require(scenes::apply(state, action, args, rules, now, admin, signals));
    }

    void denied(std::string_view code, std::string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        auto original = state;
        reject(code, [&] { run(action, args); }, at);
        require(state == original && signals.empty(), at);
    }

    void emitted(std::size_t index, std::string_view type, int id,
                 std::source_location at = std::source_location::current()) const {
        require(index < signals.size() && signals[index].type == type && signals[index].id == id, at);
    }
};

void validation() {
    scenes::validate(empty);
    require(scenes::catalog(empty) == empty);
    auto rules = sample();
    const auto catalog = scenes::catalog(rules);
    const auto& scene = catalog.at("1");
    require(scene.at("entities").at("11").at("kind") == "switch");
    for (const auto* term : {"onEnter", "onInteract", "rewards", "timers", "steps", "flagId"})
        require(catalog.dump().find(term) == std::string::npos);

    auto invalid = [&](const char* path, const Json& value, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto changed = rules;
        changed[Json::json_pointer(std::string("/scenes") + path)] = value;
        reject(code, [&] { scenes::validate(changed); }, at);
    };
    invalid("", nullptr, "INVALID_SECTION");
    invalid("/01", empty, "INVALID_ID");
    invalid("/1/name", " ", "EMPTY_TEXT");
    invalid("/2/navVersion", UINT64_MAX, "INVALID_NUMBER");
    invalid("/2/obstacles/0/min", {-1, 2, -2}, "INVALID_OBSTACLES");
    invalid("/2/obstacles/0/max", {0, 6, 2}, "SCENE_OBSTRUCTED");
    invalid("/2/obstacles/0/min/0", 0.5, "INVALID_NUMBER");
    invalid("/2/obstacles", Json(33, empty), "INVALID_OBSTACLES");
    invalid("/1/obstacles", Json::parse(R"([{"min":[1,0,0],"max":[1,0,0]}])"), "SCENE_OBSTRUCTED");
    invalid("/1/spawn", {0, 0}, "INVALID_POSITION");
    invalid("/1/spawn/0", 0.25, "INVALID_NUMBER");
    invalid("/1/radius", UINT64_MAX, "INVALID_NUMBER");
    invalid("/1/maxStep", 25, "OUT_OF_RANGE");
    invalid("/1/entities/11/position", {24, 1, 0}, "OUTSIDE_SCENE");
    invalid("/1/entities/11/once", false, "INVALID_ENTITY_COOLDOWN");
    invalid("/1/entities/11/rewards", {{"42", 1}}, "INVALID_CHEST");
    invalid("/1/entities/11/onInteract/0/entityId", 21, "UNKNOWN_SCENE_ENTITY");
    invalid("/1/entities/11/onInteract/0/state", "missing", "UNKNOWN_ENTITY_STATE");
    invalid("/1/entities/11/onInteract/2/timerId", 999, "UNKNOWN_SCENE_TIMER");
    invalid("/1/entities/11/onInteract/2/client", true, "INVALID_FIELDS");
    invalid("/1/entities/12/requiresFlags", {1001}, "UNKNOWN_SCENE_FLAG");
    invalid("/1/entities/12/requiresFlags", {102, 102}, "INVALID_SCENE_FLAGS");
    invalid("/1/entities/12/rewards/42", 0, "OUT_OF_RANGE");
    invalid("/1/entities/13/cooldownSeconds", 86401, "OUT_OF_RANGE");
    invalid("/1/entities/13/destination", 3, "INVALID_GATE");
    invalid("/1/entities/13/destination", 1, "INVALID_GATE");
    invalid("/1/gateOnly", true, "UNREACHABLE_SCENE");
    invalid("/1/zones/0/range", 0, "OUT_OF_RANGE");
    invalid("/1/zones/0/target", 101, "OUT_OF_RANGE");
    invalid("/2/entities/22/options/1/requiresState", "missing", "UNKNOWN_ENTITY_STATE");
    invalid("/2/entities/22/options/2/requiresFlags", {800}, "UNKNOWN_SCENE_FLAG");
    invalid("/2/entities/22/options/2/requiresQuest", {{"questId", 1}, {"status", "active"}}, "UNKNOWN_QUEST");
    invalid("/1/entities/12/options", empty, "INVALID_SCENE_OPTIONS");
    invalid("/1/timers/501/delaySeconds", 0, "OUT_OF_RANGE");
    invalid("/1/timers/501/steps/0", {{"op", "after"}, {"timerId", 501}}, "INVALID_SCENE_OP");
    invalid("/1/onEnter", Json(17, Json{{"op", "flag"}, {"flagId", 1}}), "INVALID_SCENE_SCRIPT");
    invalid("/1/onWin", {{"9", Json::array()}}, "UNKNOWN_EVENT_SOURCE");
    invalid("/1/onClear", {{"9", Json::array()}}, "UNKNOWN_EVENT_SOURCE");
    invalid("/2/entities/11", empty, "DUPLICATE_SCENE_ENTITY");
    invalid("/2/timers/501", empty, "INVALID_SCENE_TIMERS");
}

void journey() {
    Player p;
    require(!scenes::apply(p.state, "scene.script", empty, p.rules, 0, false, p.signals));
    p.denied("NO_ACTIVE_SCENE", "scene.interact", wheel);
    p.denied("NO_ACTIVE_SCENE", "scene.tick", empty);
    p.denied("GATE_REQUIRED", "scene.enter", {{"sceneId", 2}});
    p.denied("UNKNOWN_SCENE", "scene.enter", {{"sceneId", 3}});
    p.run("scene.enter", enter);
    p.emitted(0, "scene.enter", 1);
    p.denied("ALREADY_IN_SCENE", "scene.enter", enter);
    p.denied("UNKNOWN_SCENE_ENTITY", "scene.interact", {{"entityId", 21}});
    p.denied("ENTITY_TOO_FAR", "scene.interact", chest);
    p.denied("INVALID_FIELDS", "scene.interact", {{"entityId", 11}, {"flagId", 102}});
    p.denied("INVALID_FIELDS", "scene.tick", {{"now", 9999}});
    p.denied("INVALID_NUMBER", "scene.move", {{"position", {0, 0, UINT64_MAX}}});
    p.denied("OUTSIDE_SCENE", "scene.move", {{"position", {24, 0, 1}}});
    p.denied("SCENE_STEP_TOO_LARGE", "scene.move", {{"position", {4, 0, -1}}});

    p.run("scene.interact", wheel);
    p.emitted(0, "scene.interact", 11);
    p.emitted(1, "scene.flag", 101);
    require(p.state.at("scene").at("entities").at("11").at("state") == "running");
    require(p.state.at("scene").at("timers").at("501").at("dueAt") == 103);
    p.denied("ENTITY_ALREADY_USED", "scene.interact", wheel);
    p.run("scene.move", chest_point);
    p.now = 102;
    p.denied("SCENE_LOCKED", "scene.interact", chest);
    p.run("scene.tick", empty);
    require(p.signals.empty());
    p.state = Json::parse(p.state.dump()); // Restart before the deadline.
    p.now = 103;
    p.rules["economy"]["stackLimit"] = 3;
    p.state["inventory"]["42"] = 1;
    p.denied("STACK_LIMIT", "scene.interact", chest);
    p.state["inventory"] = empty;
    p.run("scene.interact", chest);
    p.emitted(0, "scene.flag", 102);
    p.emitted(1, "scene.interact", 12);
    p.emitted(2, "scene.flag", 103);
    require(p.state.at("inventory").at("42") == 3);
    require(p.state.at("scene").at("timers").empty());
    p.denied("ENTITY_ALREADY_USED", "scene.interact", chest);
    p.run("scene.move", {{"position", {5, 0, 0}}}); // Inclusive zone and interaction boundary.
    require(p.state.at("scene").at("entities").at("13").at("state") == "ready");
    p.run("scene.interact", gate);
    p.emitted(0, "scene.interact", 13);
    p.emitted(1, "scene.enter", 2);
    p.emitted(2, "scene.flag", 104);
    require(p.state.at("scene").at("position") == Json::array({0, 4, 0}));
    p.run("scene.interact", {{"entityId", 21}});
    const Json choice{{"entityId", 22}, {"optionId", 1}};
    p.denied("SCENE_OPTION_REQUIRED", "scene.interact", {{"entityId", 22}});
    p.denied("SCENE_LOCKED", "scene.choose", {{"entityId", 22}, {"optionId", 2}});
    p.run("scene.choose", choice);
    p.emitted(0, "scene.interact", 22);
    p.emitted(1, "scene.flag", 106);
    require(p.state.at("scene").at("entities").at("22").at("state") == "east");
    p.denied("ENTITY_COOLDOWN", "scene.choose", choice);
    p.now = 108;
    p.run("scene.tick", empty);
    require(!p.state.at("scene").at("entities").at("22").contains("state"));
    require(p.state.at("scene").at("entities").at("22").at("usedAt") == 103);
    p.run("scene.choose", choice);
    require(p.signals.size() == 1);
    p.now = 112;
    p.denied("ENTITY_COOLDOWN", "scene.interact", {{"entityId", 21}});
    p.now = 113;
    p.run("scene.interact", {{"entityId", 21}});
    p.run("scene.enter", enter);
    p.run("scene.move", chest_point);
    p.denied("ENTITY_ALREADY_USED", "scene.interact", chest);
    p.now = 110;
    p.denied("CLOCK_ROLLBACK", "scene.tick", empty);
}

void triggers() {
    Player p;
    p.rules["combat"]["encounters"]["5"] = empty;
    p.rules["dungeons"]["7"] = empty;
    auto& scene = p.rules["scenes"]["1"];
    scene["onWin"]["5"] = Json::parse(R"([{"op":"flag","flagId":301},{"op":"after","timerId":501}])");
    scene["onClear"]["7"] = Json::parse(R"([{"op":"flag","flagId":302}])");
    p.rules["scenes"]["3"] = Json::parse(R"({
        "name":"Quay","spawn":[0,0,0],"radius":1,"maxStep":1,"entities":{},"requiresFlags":[302]
    })");
    scenes::validate(p.rules);
    auto react = [&](const Signal& event) {
        p.signals.clear();
        scenes::react(p.state, event, p.rules, p.now, p.signals);
    };
    react({"combat.win", 5});
    require(!p.state.contains("scene"));
    p.run("scene.enter", enter);
    react({"scene.flag", 5});
    require(p.signals.empty());
    react({"combat.win", 4});
    require(p.signals.empty());
    react({"combat.win", 5});
    p.emitted(0, "scene.flag", 301);
    ++p.now;
    react({"combat.win", 5});
    require(p.signals.empty());
    p.denied("SCENE_LOCKED", "scene.enter", {{"sceneId", 3}});
    react({"dungeon.clear", 7});
    p.emitted(0, "scene.flag", 302);
    p.run("scene.enter", {{"sceneId", 3}});
    p.now = 103;
    p.run("scene.tick", empty);
    p.emitted(0, "scene.flag", 102); // First deadline survives rescheduling and leaving.
    p.run("scene.tick", empty);
    require(p.signals.empty());
    react({"combat.win", 5});
    require(p.state.at("scene").at("timers").empty());
}

void branching() {
    Player p;
    p.rules["world"]["quests"]["7"] = {{"target", 1}};
    auto& scene = p.rules["scenes"]["1"];
    scene["onEnter"] = Json::parse(R"([{"op":"quest","condition":{"questId":7,"status":"active"},
        "then":[{"op":"flag","flagId":301}],"else":[{"op":"flag","flagId":302}]}])");
    scene["entities"]["11"]["requiresQuest"] = {{"questId", 7}, {"status", "completed"}};
    scene["zones"][0]["onLeave"].push_back({{"op", "reset"}, {"entityId", 11}});
    auto invalid = p.rules;
    invalid["scenes"]["1"]["onEnter"][0]["then"] = scene.at("onEnter");
    reject("INVALID_SCENE_OP", [&] { scenes::validate(invalid); });
    invalid = p.rules;
    invalid["scenes"]["1"]["onEnter"][0]["condition"]["status"] = "any";
    reject("INVALID_SCENE_QUEST", [&] { scenes::validate(invalid); });
    scenes::validate(p.rules);
    Player other = p;
    other.run("scene.enter", enter);
    other.emitted(1, "scene.flag", 302);
    p.state["world"]["quests"]["7"] = {{"startedAt", 50}};
    p.run("scene.enter", enter);
    p.emitted(1, "scene.flag", 301);
    p.denied("SCENE_QUEST_REQUIRED", "scene.interact", wheel);
    p.state["world"]["quests"]["7"]["completedAt"] = 100;
    p.run("scene.interact", wheel);
    p.run("scene.move", chest_point);
    const Json region{{"position", {7, 0, 0}}};
    p.run("scene.move", region);
    p.run("scene.move", region);
    require(p.state.at("scene").at("regions").at("71").at("visits") == 1);
    p.run("scene.move", chest_point);
    require(!p.state.at("scene").at("entities").at("11").contains("state"));
    p.run("scene.move", {{"position", {3, 0, 0}}});
    p.denied("ENTITY_ALREADY_USED", "scene.interact", wheel);
    p.run("scene.move", region);
    p.emitted(0, "scene.flag", 105);
    p.run("scene.move", chest_point);
    p.run("scene.move", region);
    require(p.signals.empty() && p.state.at("scene").at("regions").at("71").at("visits") == 2);
}

void collisions() {
    Player p;
    auto& scene = p.rules["scenes"]["1"];
    scene["obstacles"] = Json::parse(R"([{"min":[2,-1,-1],"max":[2,1,1]}])");
    scenes::validate(p.rules);
    p.run("scene.enter", enter);
    p.denied("SCENE_OBSTRUCTED", "scene.move", chest_point);
    p.denied("SCENE_OBSTRUCTED", "scene.move", {{"position", {2, 1, 1}}});
    p.denied("SCENE_OBSTRUCTED", "scene.move", {{"position", {3, 0, 1}}});
    p.run("scene.move", {{"position", {3, 0, 2}}});
    p.run("scene.move", {{"position", {3, 0, 0}}});
    p.denied("SCENE_OBSTRUCTED", "scene.interact", wheel);
    p.denied("SCENE_OBSTRUCTED", "scene.move", {{"position", {0, 0, 0}}});
    p.run("scene.move", {{"position", {3, 0, 2}}});
    p.run("scene.move", {{"position", {0, 0, 0}}});
    p.run("scene.interact", wheel);
    p.now += 3;
    p.denied("SCENE_OBSTRUCTED", "scene.move", chest_point);
    require(!p.state.at("scene").at("flags").contains("102"));
    p.run("scene.tick", empty);
    p.emitted(0, "scene.flag", 102);
}

void limits() {
    Player p;
    p.now = 253402300798;
    p.run("scene.enter", enter);
    p.denied("INVALID_TIME", "scene.interact", wheel);
    p.now = INT64_MAX;
    p.denied("INVALID_TIME", "scene.tick", empty);
    p.now = 253402300799;
    p.state["scene"]["flags"]["101"] = false;
    p.denied("INVALID_SCENE_STATE", "scene.tick", empty);
    p.state["scene"]["flags"] = empty;
    p.state["scene"]["timers"]["501"] = {{"sceneId", 1}, {"dueAt", UINT64_MAX}};
    p.denied("INVALID_NUMBER", "scene.tick", empty);
}
} // namespace

int main() {
    validation();
    journey();
    triggers();
    branching();
    collisions();
    limits();
}
