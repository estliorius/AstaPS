#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/field.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using domain::Error;
using std::string_view;
constexpr std::int64_t epoch = 2000000000;
const Json empty = Json::object();
const Json start{{"fieldId", 1}, {"avatarId", 7}};
const Json strike{{"skill", "strike"}};
const Json burst{{"skill", "burst"}};

void require(bool valid, std::source_location origin = std::source_location::current()) {
    if (!valid) throw std::runtime_error("Field assertion at line " + std::to_string(origin.line()));
}

template<class F>
void rejects(string_view code, F work, std::source_location origin = std::source_location::current()) {
    try {
        work();
    } catch (const Error& failure) {
        if (code == failure.what()) return;
        throw std::runtime_error("At line " + std::to_string(origin.line()) + " received " + failure.what());
    }
    throw std::runtime_error("Expected failure at line " + std::to_string(origin.line()));
}

Json sample() {
    auto result = Json::object();
    for (auto name : {"scenes.json", "field.json"}) {
        std::ifstream f(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(f.good());
        result.update(Json::parse(f));
    }
    return result;
}

struct Game {
    domain::Rules rules;
    Json state = Json::parse(R"({
      "schema":1,"profile":{"level":1},"inventory":{},"mail":[],
      "world":{"avatars":{"7":{}},"activeAvatarId":7}
    })");
    std::int64_t now = epoch;
    explicit Game(Json settings = sample()) : rules(std::move(settings)) {}

    void act(string_view action, const Json& args = empty) {
        auto copy = state;
        rules.apply(copy, action, args, now, false);
        state.swap(copy);
    }

    void denied(string_view code, string_view action, const Json& args = empty,
                std::source_location line = std::source_location::current()) {
        auto prior = state;
        rejects(code, [&] { act(action, args); }, line);
        require(prior == state, line);
    }

    void enter() { act("scene.enter", {{"sceneId", 1}}); }
    void begin() { enter(); act("field.start", start); }
    void at(int seconds) { now = epoch + seconds; }
    const Json& run() const { return state.at("field").at("active"); }
    const Json& enemy() const { return run().at("enemies").front(); }
    auto health() const { return run().at("member").at("hp").get<int>(); }
    const Json& history() const { return state.at("field").at("records").at("1"); }
};

void validation() {
    auto data = sample();
    auto invalid = [&](const char* path, Json value, string_view code) {
        auto doc = data;
        doc["field"]["1"][Json::json_pointer(path)] = std::move(value);
        rejects(code, [&] { domain::Rules reject(doc); });
    };
    invalid("/radius", 13, "OUT_OF_RANGE");
    invalid("/sceneId", 99, "UNKNOWN_SCENE");
    invalid("/durationSeconds", 181, "OUT_OF_RANGE");
    invalid("/anchor", {999, 0, 0}, "OUTSIDE_SCENE");
    invalid("/enemies/0/position", {0, 0, 0}, "INVALID_ENEMY_POSITION");
    invalid("/enemies/0/position", {1, 2, 0}, "INVALID_ENEMY_POSITION");
    invalid("/enemies/0/moveEvery", 0, "OUT_OF_RANGE");
    invalid("/enemies/0/position", {-2, 0, 0}, "INVALID_ENEMY_POSITION");
    invalid("/enemies/1", data.at("field").at("1").at("enemies").front(), "DUPLICATE_ENTITY");
    invalid("/obstacles", Json::parse(R"([{"min":[1,0,-3],"max":[1,0,3]}])"), "INVALID_ENEMY_POSITION");
    invalid("/obstacles", Json::parse(R"([{"min":[0,0,-1],"max":[0,0,1]}])"), "INVALID_FIELD_ORIGIN");
    invalid("/obstacles/0/max/1", 1, "INVALID_FIELD_WALL");
}

void duel() {
    Game game;
    game.denied("WRONG_FIELD_SCENE", "field.start", start);
    game.enter();
    game.denied("AVATAR_NOT_OWNED", "field.start", {{"fieldId", 1}, {"avatarId", 8}});
    game.act("field.start", start);
    game.denied("BATTLE_IN_PROGRESS", "field.start", start);
    game.denied("FIELD_IN_PROGRESS", "scene.move", {{"position", {1, 0, 0}}});
    game.denied("INVALID_FIELD_STEP", "field.move", {{"position", {1, 0, 1}}});
    game.denied("INVALID_FIELD_STEP", "field.move", {{"position", {0, 1, 0}}});
    game.denied("NO_FIELD_TARGET", "field.skill", {{"skill", "burst"}, {"target", 987}});
    game.denied("INVALID_FIELDS", "field.skill", {{"skill", "burst"}, {"damage", 999}});
    game.denied("FULL_HEALTH", "field.skill", {{"skill", "mend"}});
    game.denied("UNKNOWN_FIELD_SKILL", "field.skill", {{"skill", "clear"}});
    game.act("field.skill", strike);
    require(game.enemy().at("hp") == 14);
    game.denied("FIELD_SKILL_COOLDOWN", "field.skill", burst);
    game.act("field.move", {{"position", {1, 0, 0}}});
    game.denied("FIELD_MOVE_COOLDOWN", "field.move", {{"position", {0, 0, 0}}});
    game.at(1);
    game.denied("INVALID_FIELD_STEP", "field.move", {{"position", {2, 0, 0}}});
    game.act("field.skill", strike);
    require(game.history().at("wins") == 1);
    require(game.state.at("inventory") == Json({{"101", 1}, {"102", 2}}));
    require(game.state.at("scene").at("position") == Json::array({0, 0, 0}));
    game.denied("NO_ACTIVE_FIELD", "field.skill", strike);
    game.denied("FIELD_COOLDOWN", "field.start", start);
    game.at(11);
    game.act("field.start", start);
    game.act("field.skill", burst);
    require(game.history().at("wins") == 2 && game.state.at("inventory").at("102") == 2);
    require(game.state.at("inventory").at("101") == 2);
}

void targeting() {
    Game g;
    g.begin();
    g.denied("NOT_FOCUSED", "field.focus", {{"mode", "exit"}});
    g.denied("INVALID_FOCUS", "field.focus", {{"mode", "enter"}, {"forward", {0, 0, 0}}});
    g.denied("INVALID_FOCUS", "field.focus", {{"mode", "enter"}, {"forward", {1, 1, 0}}});
    g.act("field.focus", {{"mode", "enter"}, {"forward", {-1, 0, 0}}});
    g.denied("ALREADY_FOCUSED", "field.focus", {{"mode", "enter"}, {"forward", {1, 0, 0}}});
    g.denied("NO_FIELD_TARGET", "field.skill", strike);
    g.act("field.focus", {{"mode", "update"}, {"forward", {1, 0, 1}}});
    g.denied("NO_FIELD_TARGET", "field.lock", {{"target", 112}});
    g.act("field.lock", {{"target", 111}});
    require(g.run().at("lock") == 111);
    g.denied("ALERT_MISMATCH", "field.observe", {{"entityId", 111}, {"alert", true}});
    g.act("field.observe", {{"entityId", 111}, {"alert", false}});
    require(g.run().at("observed").at("111").at("hp") == 32);
    g.act("field.skill", strike);
    g.act("field.lock", {{"target", 0}});
    g.act("field.focus", {{"mode", "exit"}});
    require(!g.run().contains("lock") && !g.run().contains("focus"));
    g.at(4);
    g.act("field.observe", {{"entityId", 111}, {"alert", true}});
    require(g.run().at("observed").at("111").at("hp") == 14);
    g.at(190);
    g.denied("INVALID_FIELDS", "field.skill", {{"skill", "guard"}, {"damage", 200}});
    g.act("field.tick");
    require(g.history().at("defeats") == 1);
}

void chase() {
    Game game;
    game.begin();
    game.at(3);
    game.act("field.tick");
    require(game.enemy().at("position") == Json::array({1, 0, 0}));
    game.at(4);
    game.act("field.tick");
    require(game.enemy().at("strikeAt") == epoch + 7);
    game.at(5);
    game.act("field.move", {{"position", {0, 0, -1}}});
    game.at(7);
    game.act("field.tick");
    require(game.health() == 100 && !game.enemy().contains("strikeAt"));
    game.at(6);
    game.denied("CLOCK_ROLLBACK", "field.tick");

    Game shield;
    shield.begin();
    shield.at(5);
    shield.act("field.skill", {{"skill", "guard"}});
    shield.at(7);
    shield.act("field.tick");
    require(shield.health() == 99);
    shield.denied("FIELD_SKILL_COOLDOWN", "field.skill", {{"skill", "guard"}});
    shield.act("field.skill", {{"skill", "mend"}});
    require(shield.health() == 100);
    shield.at(8);
    shield.act("field.retreat");
    require(shield.state.at("field").at("last").at("result") == "retreat");
    require(shield.state.at("inventory").empty() && !shield.state.at("field").contains("records"));

    auto detour = sample();
    detour["field"]["1"]["obstacles"] = Json::parse(R"([{"min":[1,0,-1],"max":[1,0,1]}])");
    Game wall(detour);
    wall.begin();
    wall.denied("NO_FIELD_TARGET", "field.skill", burst);
    wall.denied("INVALID_FIELD_STEP", "field.move", {{"position", {1, 0, 0}}});
    wall.at(15);
    wall.act("field.tick");
    const auto pos = wall.enemy().at("position");
    require(pos[0] == 0 && std::abs(pos[2].get<int>()) == 1);
}

void catch_up() {
    Game normal, restored;
    normal.begin();
    restored.state = Json::parse(normal.state.dump());
    for (int i = 1; i <= 30; ++i) {
        normal.at(i);
        normal.act("field.tick");
    }
    restored.at(30);
    restored.act("field.tick");
    require(normal.state == restored.state && normal.health() < 100);
    restored.at(65536);
    restored.act("field.skill", burst);
    require(restored.state.at("field").at("last").at("result") == "timeout");
    require(restored.state.at("field").at("last").at("seconds") == 90 && restored.history().at("defeats") == 1);
    auto hard = sample();
    hard["field"]["1"]["enemies"][0]["attack"] = 250;
    Game defeated(hard);
    defeated.begin();
    defeated.at(7);
    defeated.act("field.skill", burst);
    require(defeated.state.at("field").at("last").at("result") == "defeat");
    require(defeated.history().at("wins") == 0 && defeated.state.at("inventory").empty());
}

void settlement() {
    auto data = sample();
    data["economy"]["slots"] = 2;
    data["field"]["2"]["rewards"] = {{"101", 1}};
    data["field"]["2"].erase("firstRewards");
    data["field"]["1"]["cooldownSeconds"] = 12;
    data["scenes"]["1"]["onFieldClear"]["1"] = Json::parse(R"([{"op":"flag","flagId":921}])");
    data["stories"] = Json::parse(R"({"88":{"title":"Report","start":1,"stages":{
        "1":{"type":"objective","text":"Win","signal":"field.clear","id":1,"target":1,"next":2},
        "2":{"type":"ending","text":"Ready"}}}})");
    Game game(data);
    game.state["inventory"]["9"] = 1;
    game.act("story.start", {{"storyId", 88}});
    game.begin();
    game.act("field.skill", burst);
    require(game.state.at("stories").at("88").contains("completedAt"));
    require(game.state.at("scene").at("flags").contains("921"));
    require(game.history().contains("pendingRewards") && game.state.at("inventory").size() == 1);
    game.denied("FIELD_CLAIM_REQUIRED", "field.start", start);
    const Json claim{{"fieldId", 1}};
    game.denied("INVENTORY_FULL", "field.claim", claim);
    game.act("inventory.discard", {{"items", {{"9", 1}}}});
    game.act("field.claim", claim);
    game.denied("REWARD_NOT_READY", "field.claim", claim);
    game.denied("FIELD_COOLDOWN", "field.start", start);
    game.at(12);
    game.act("field.start", start);
    require(game.state.at("inventory").size() == 2);
}
} // namespace

int main() {
    try {
        validation();
        duel();
        targeting();
        chase();
        catch_up();
        settlement();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
