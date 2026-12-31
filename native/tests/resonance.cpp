#include "example_rules.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/scenes.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace {
constexpr std::int64_t epoch = 1700000000;
const Json team{{"fieldId", 3}, {"avatarId", 7}, {"party", true}};
const Json first{{"sceneId", 1}, {"areaId", 91}}, second{{"sceneId", 1}, {"areaId", 92}};
const Json switch_to{{"avatarId", 8}}, switch_back{{"avatarId", 7}};
const Json story{{"storyId", 8}};
Json config() {
    auto data = examples({"scenes.json", "field.json", "resonance.json"});
    data["stories"]["8"] = examples({"stories.json"}).at("stories").at("8");
    data["scenes"]["1"]["onReaction"]["3"] = Json::parse(R"([{"op":"flag","flagId":715}])");
    return data;
}
template<class F>
void deny(string_view code, F fn, std::source_location at = std::source_location::current()) {
    try { fn(); }
    catch (const domain::Error& e) {
        if (code == e.what()) return;
        throw std::runtime_error("Unexpected error " + std::string(e.what()) + " at " + std::to_string(at.line()));
    }
    require(false, at);
}
struct Game {
    domain::Rules rules;
    std::int64_t now = epoch;
    Json state = Json::parse(R"({
      "schema":1,"profile":{"level":1},"inventory":{},"mail":[],
      "world":{"activeTeamId":1,"activeAvatarId":7,"avatars":{"7":{},"8":{},"9":{}},
               "teams":{"1":{"avatarIds":[7,8]}}}
    })");
    explicit Game(Json data = config()) : rules(std::move(data)) {}
    void act(string_view action, const Json& args = empty) {
        auto copy = state;
        rules.apply(copy, action, args, now, false);
        state.swap(copy);
    }
    void reject(string_view code, string_view op, const Json& args = empty,
                std::source_location where = std::source_location::current()) {
        const auto original = state;
        deny(code, [&] { act(op, args); }, where);
        require(original == state, where);
    }
    void enter() { act("scene.enter", {{"sceneId", 1}}); }
    void prepare() {
        enter();
        act("resonance.attune", first);
        act("team.switch", switch_to);
        act("resonance.attune", second);
        act("team.switch", switch_back);
    }
    const Json& run() const { return state.at("field").at("active"); }
    const Json& last() const { return state.at("field").at("last"); }
};
void guards() {
    auto data = config();
    data["resonance"]["91"]["school"] = "other";
    deny("UNKNOWN_SCHOOL", [&] { domain::Rules bad(data); });
    data = config();
    data["resonance"]["91"]["position"] = {31, 0, 0};
    deny("OUTSIDE_SCENE", [&] { domain::Rules bad(data); });
    data = config();
    data["scenes"]["2"]["onReaction"]["3"] = data.at("scenes").at("1").at("onReaction").at("3");
    deny("WRONG_EVENT_SCENE", [&] { domain::Rules bad(data); });
    data = config();
    data["scenes"]["1"]["onCoop"]["42"] = data.at("scenes").at("1").at("onReaction").at("3");
    deny("UNKNOWN_EVENT_SOURCE", [&] { domain::Rules bad(data); });

    Game g;
    g.reject("WRONG_SCENE", "resonance.attune", first);
    g.enter();
    g.reject("UNKNOWN_STATION", "resonance.attune", {{"sceneId", 1}, {"areaId", 99}});
    g.reject("INVALID_FIELDS", "resonance.attune", {{"sceneId", 1}, {"areaId", 91}, {"avatarId", 8}});
    g.act("scene.move", {{"position", {0, 0, 4}}});
    g.reject("ENTITY_TOO_FAR", "resonance.attune", first);
    g.act("scene.move", {{"position", {0, 0, 0}}});
    g.reject("INVALID_FIELD_PARTY", "field.start", {{"fieldId", 1}, {"avatarId", 7}, {"party", {8}}});
    g.reject("NOT_IN_ACTIVE_TEAM", "field.start", {{"fieldId", 3}, {"avatarId", 9}, {"party", true}});
    g.act("field.start", {{"fieldId", 1}, {"avatarId", 7}});
    g.reject("ATTUNEMENT_REQUIRED", "field.pulse");
    g.reject("NO_FIELD_PARTY", "field.switch", switch_to);
    g.reject("FIELD_IN_PROGRESS", "team.switch", switch_to);
    g.reject("BATTLE_IN_PROGRESS", "resonance.attune", first);
    g.act("field.retreat");
    g.act("resonance.attune", first);
    g.reject("RESONANCE_UNCHANGED", "resonance.attune", first);
    --g.now;
    g.reject("CLOCK_ROLLBACK", "resonance.attune", second);
}

void hooks() {
    auto data = config();
    data.update(examples({"bargains.json", "devices.json", "combat.json", "dungeons.json"}));
    auto& scene = data["scenes"]["1"];
    auto script = [](int flag) { return Json::array({{{"op", "flag"}, {"flagId", flag}}}); };
    scene["onDevice"]["601"] = script(716);
    scene["onDeal"]["81"] = script(717);
    scene["onCoop"]["4"] = script(718);
    Game g(data);
    const auto public_rules = g.rules.catalog();
    const domain::SignalSources index(data);
    for (auto name : {"onDevice", "onDeal", "onCoop"}) require(!public_rules.at("scenes").at("1").contains(name));
    for (int id = 715; id <= 718; ++id) require(index.contains("scene.flag", id));
    g.state["inventory"]["101"] = 12;
    g.enter();
    g.act("devices.place", {{"deviceId", 601}});
    require(g.state.at("scene").at("flags").contains("716"));
    g.act("bargains.offer", {{"bargainId", 81}, {"price", 7}});
    require(g.state.at("scene").at("flags").contains("717"));
    domain::Signals signals;
    domain::scenes::react(g.state, {"dungeon.clear", 4}, data, g.now, signals);
    require(!g.state.at("scene").at("flags").contains("718"));
    domain::scenes::react(g.state, {"dungeon.coop", 4}, data, g.now, signals);
    require(g.state.at("scene").at("flags").contains("718"));
    require(signals.size() == 1 && signals.front().type == "scene.flag" && signals.front().id == 718);
    scene["onCoop"]["1"] = script(719);
    deny("UNKNOWN_EVENT_SOURCE", [&] { domain::Rules bad(data); });
    scene["onCoop"].erase("1");
    data["scenes"]["2"]["onDeal"]["81"] = script(719);
    deny("WRONG_EVENT_SCENE", [&] { domain::Rules bad(data); });
    g.state.erase("world");
    g.reject("EMPTY_ROSTER", "resonance.attune", first);
}

void chain() {
    Game g;
    require(!g.rules.catalog().at("scenes").at("1").contains("onReaction"));
    g.prepare();
    g.act("story.start", story);
    g.act("field.start", team);
    g.reject("INVALID_FIELDS", "field.pulse", {{"damage", 900}});
    g.reject("NOT_IN_FIELD_PARTY", "field.switch", {{"avatarId", 9}});
    g.reject("ALREADY_ON_FIELD", "field.switch", switch_back);
    g.act("field.pulse");
    require(g.run().at("lastPulse").at("damage") == 81 && g.run().at("lastPulse").at("hits") == 3);
    require(g.run().at("enemies")[0].at("mark") == "ember");
    g.act("field.switch", switch_to);
    g.reject("SWITCH_COOLDOWN", "field.switch", switch_back);
    g.reject("FIELD_SKILL_COOLDOWN", "field.pulse");
    // Reopen with a changed station. An active party keeps its original abilities.
    auto changed = config();
    changed["resonance"]["92"]["school"] = "stone";
    changed["resonance"]["94"] = {{"name", "cold"}, {"sceneId", 1}, {"range", 2},
                                    {"position", {1, 0, 1}}, {"school", "frost"}};
    Game restored(changed);
    restored.state = Json::parse(g.state.dump());
    restored.now++;
    restored.act("field.pulse");
    const auto& last = restored.last();
    require(last.at("result") == "win" && last.at("reactions") == 3 && last.at("finisher") == 8);
    require(last.at("lastPulse").at("damage") == 127);
    require(restored.state.at("scene").at("flags").contains("715"));
    require(restored.state.at("stories").at("8").contains("completedAt"));
    require(restored.state.at("world").at("activeAvatarId") == 7);
    restored.act("story.claim", story);
    restored.reject("REWARD_ALREADY_CLAIMED", "story.claim", story);
    restored.reject("NO_ACTIVE_FIELD", "field.pulse");
}

void expiry_and_cover() {
    auto data = config();
    auto& fight = data["field"]["3"];
    fight["obstacles"].push_back({{"min", {0, 0, -1}}, {"max", {0, 0, -1}}});
    for (auto& enemy : fight["enemies"]) enemy["hp"] = 500;
    Game g(data);
    g.prepare();
    g.act("field.start", team);
    g.act("field.pulse");
    require(g.run().at("lastPulse").at("hits") == 2 && g.run().at("enemies")[2].at("hp") == 500);
    g.now += 2;
    g.act("field.switch", switch_to);
    g.now += 2;
    g.act("field.switch", switch_back);
    g.reject("FIELD_SKILL_COOLDOWN", "field.pulse");
    g.now += 2;
    g.act("field.switch", switch_to);
    g.act("field.pulse");
    require(g.run().at("lastPulse").at("reactions") == 0);
    require(g.run().at("enemies")[0].at("mark") == "frost");
    require(!g.run().at("enemies")[0].contains("strikeAt"));
    require(g.run().at("enemies")[0].at("attackAt") >= g.now + 3);
    require(!g.state.at("scene").at("flags").contains("715"));
}

void reserve_and_shield() {
    auto settings = config();
    auto& sample = settings["field"]["1"]["enemies"][0];
    sample["reach"] = 2;
    sample["attack"] = 200;
    sample["windup"] = 1;
    sample["attackEvery"] = 2;
    Game g(settings);
    g.prepare();
    auto start = team;
    start["fieldId"] = 1;
    g.act("field.start", start);
    g.now += 2;
    g.act("field.pulse");
    require(g.run().at("member").at("avatarId") == 8);
    require(g.run().at("party").at("bench").at("7").at("hp") == 0);
    require(g.run().at("party").at("lastSwitch").at("auto") == true && !g.run().contains("lastPulse"));
    g.now += 2;
    g.reject("MEMBER_DEFEATED", "field.switch", switch_back);
    g.now++;
    g.act("field.tick");
    require(g.last().at("result") == "defeat" && g.state.at("inventory").empty());

    sample["attack"] = 17;
    Game tank(settings);
    tank.enter();
    tank.act("resonance.attune", {{"sceneId", 1}, {"areaId", 93}});
    tank.act("field.start", start);
    tank.act("field.pulse");
    tank.now += 2;
    tank.act("field.tick");
    require(tank.run().at("member").at("hp") == 100);
    require(tank.run().at("attunements").at("7").at("shield") == 8);
    tank.now += 3;
    tank.act("field.tick");
    require(tank.run().at("member").at("hp") == 83);
}
} // namespace

int main() {
    guards();
    hooks();
    chain();
    expiry_and_cover();
    reserve_and_shield();
}
