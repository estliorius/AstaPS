#include "example_rules.hpp"
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/players.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

namespace {
namespace battle = domain::combat;
Json player() {
    return {{"profile", {{"level", 1}}}, {"inventory", empty},
            {"world", {{"avatars", {{"7", empty}}}}}};
}

const auto scenario = examples({"combat.json"}).at("combat").at("encounters").at("71");
const Json members = {battle::party_member(player(), 11, 7), battle::party_member(player(), 12, 7)};
const Json basic{{"skill", "basic"}}, flare{{"skill", "flare"}}, mend{{"skill", "mend"}}, guard{{"skill", "guard"}};

template<class F>
void rejected(std::string_view code, F operation, std::source_location at = std::source_location::current()) {
    try {
        operation();
        require(false, at);
    } catch (const domain::Error& e) {
        if (code != e.what()) throw std::runtime_error("At line " + std::to_string(at.line()) + " got " + e.what());
    }
}

Json enemy(const Json& moves, int hp = 144) {
    return {{"name", "dummy"}, {"hp", hp}, {"attack", 14}, {"defense", 1}, {"pattern", {{"opening", moves}}}};
}

Json fight(const Json& wave) {
    return battle::party_start({{"turnLimit", 24}, {"waves", Json::array({wave})}}, 71, members, 100);
}

void checks() {
    auto broken = [&](string_view code, const Json& spec) {
        rejected(code, [&] { fight(Json::array({spec})); });
    };
    broken("INVALID_ENEMY_MOVE", enemy({"blocked"}));
    broken("INVALID_ENEMY_DECK", enemy(Json::array()));
    broken("INVALID_ENEMY_DECK", enemy(Json::array_t(13, "strike")));
    auto invalid = enemy({"slam"});
    invalid["chargeEvery"] = 2;
    broken("AMBIGUOUS_ENEMY_PATTERN", invalid);
    invalid.erase("chargeEvery");
    invalid["pattern"]["below"] = 100;
    broken("INCOMPLETE_ENEMY_PHASE", invalid);
    invalid["pattern"]["final"] = {"strike"};
    broken("OUT_OF_RANGE", invalid);

    const auto start = battle::party_start(scenario, 71, members, 100);
    for (const auto* key : {"turn", "answer", "kind", "phase", "unknown"}) {
        auto changed = start;
        changed["enemies"][0]["intent"][key] = 1.0;
        auto copy = changed;
        rejected("INVALID_ENEMY_INTENT", [&] { battle::party_turn(changed, 11, basic, 101); });
        require(changed == copy);
    }
    auto missing = start;
    missing["enemies"][0].erase("intent");
    rejected("INVALID_ENEMY_INTENT", [&] { battle::party_turn(missing, 11, basic, 101); });
    auto legacy = scenario;
    legacy["waves"][0][0].erase("pattern");
    auto old = battle::party_start(legacy, 71, members, 100);
    require(!old.at("enemies")[0].contains("intent"));
    old["enemies"][0]["intent"] = start.at("enemies")[0].at("intent");
    rejected("INVALID_ENEMY_INTENT", [&] { battle::party_turn(old, 11, guard, 101); });
}

void patterns() {
    auto begin = [](const char* kind) { return fight(Json::array({enemy({kind})})); };
    auto slam = begin("slam");
    auto riposte = slam;
    battle::party_turn(slam, 11, basic, 100);
    require(slam["members"][0]["hp"] == 72 && slam["members"][1]["hp"] == 100);
    battle::party_turn(riposte, 11, guard, 100);
    require(riposte["enemies"][0]["hp"] == 135 && riposte["members"][0]["hp"] == 100);
    auto last = fight(Json::array({enemy({"slam"}, 9)}));
    require(battle::party_turn(last, 11, guard, 101) == "win");
    require(!last.at("enemies")[0].contains("intent"));

    auto sweep = begin("sweep");
    battle::party_turn(sweep, 11, guard, 101);
    require(sweep["members"][0]["hp"] == 93 && sweep["members"][1]["hp"] == 86);
    auto pair = fight(Json::array({enemy({"sweep"}), enemy({"sweep"})}));
    battle::party_turn(pair, 12, {{"skill", "flare"}, {"target", 2}}, 101, battle::Tempo::exposed);
    require(pair["members"][0]["hp"] == 90 && pair["members"][1]["hp"] == 90);
    require(pair["enemies"][0]["hp"] == 144 && pair["enemies"][1]["hp"] == 101);
    auto saved = pair;
    rejected("SKILL_COOLDOWN", [&] { battle::party_turn(pair, 12, flare, 101); });
    require(pair == saved);

    auto shell = begin("shell");
    auto chipped = shell;
    battle::party_turn(shell, 11, basic, 101);
    require(shell["enemies"][0]["hp"] == 127 && shell["members"][0]["hp"] == 100);
    battle::party_turn(chipped, 11, flare, 101, battle::Tempo::pressure);
    require(chipped["enemies"][0]["hp"] == 134 && chipped["members"][0]["hp"] == 79);

    auto heal = fight(Json::array({enemy({"strike", "siphon"})}));
    battle::party_turn(heal, 12, basic, 101);
    require(heal["members"][1]["hp"] == 86 && heal["enemies"][0]["hp"] == 127);
    auto stop = heal;
    battle::party_turn(heal, 11, basic, 102);
    require(heal["members"][0]["hp"] == 100 && heal["members"][1]["hp"] == 72);
    require(heal["enemies"][0]["hp"] == 124);
    battle::party_turn(stop, 11, mend, 102);
    require(stop["members"][1]["hp"] == 100 && stop["enemies"][0]["hp"] == 127);
}

void transitions() {
    auto config = scenario;
    auto& unit = config.at("waves")[0][0];
    unit["hp"] = 34;
    unit["pattern"] = {{"opening", {"strike"}}, {"below", 50}, {"final", {"sweep", "slam"}}};
    auto next = battle::party_start(config, 71, members, 100);
    battle::party_turn(next, 11, basic, 101);
    const auto& first = next.at("enemies")[0];
    require(first.at("hp") == 17 && first.at("intent").at("phase") == 2);
    require(first.at("intent").at("turn") == 2 && first.at("intent").at("kind") == "slam");
    require(next.at("members")[0].at("hp") == 86);
    battle::party_turn(next, 12, guard, 102);
    require(next.at("enemies")[0].at("hp") == 8);
    require(battle::party_turn(next, 11, basic, 103) == "win");

    config.at("waves")[0][0]["hp"] = 1;
    config.at("waves").push_back(Json::array({enemy({"slam", "shell"})}));
    auto crossing = battle::party_start(config, 71, members, 100);
    battle::party_turn(crossing, 11, basic, 101);
    require(crossing.at("wave") == 2 && crossing.at("members") == members);
    require(crossing.at("enemies")[0].at("intent").at("answer") == "basic");
    config["turnLimit"] = 2;
    auto defeat = battle::party_start(config, 71, members, 100);
    battle::party_turn(defeat, 11, basic, 101);
    require(battle::party_turn(defeat, 12, guard, 102) == "defeat");
    require(!defeat.at("enemies")[0].contains("intent"));
}

void campaign() {
    auto data = examples({"combat.json", "scenes.json", "dungeons.json"});
    data["stories"]["11"] = examples({"stories.json"}).at("stories").at("11");
    data["scenes"]["1"]["onWin"]["71"] = Json::parse(R"([{"op":"flag","flagId":756}])");
    auto state = player();
    std::int64_t now = 100;
    auto act = [&](const domain::Rules& rules, string_view action, const Json& args) {
        rules.apply(state, action, args, ++now, false);
    };
    domain::Rules original(data);
    const Json story{{"storyId", 11}};
    act(original, "story.start", story);
    act(original, "story.choose", {{"storyId", 11}, {"stageId", 1}, {"choiceId", 1}});
    act(original, "scene.enter", {{"sceneId", 1}});
    act(original, "combat.start", {{"encounterId", 71}, {"avatarId", 7}});
    data["combat"]["encounters"]["71"]["waves"][0][0]["pattern"]["opening"] = {"strike"};
    domain::Rules changed(data);
    int turn = 0;
    for (const auto* skill : {"guard", "flare", "basic", "mend", "basic", "flare", "guard", "mend", "basic", "basic"}) {
        const auto& pending = state.at("combat").at("active").at("enemies")[0].at("intent");
        require(pending.at("turn") == ++turn && pending.value("answer", "basic") == skill);
        if (turn == 6) require(pending.at("phase") == 2);
        act(changed, "combat.turn", {{"skill", skill}});
    }
    require(state.at("combat").at("last").at("result") == "win");
    require(state.at("stories").at("11").at("stageId") == 4);
    require(state.at("scene").at("flags").at("756") == true);
    act(changed, "story.continue", {{"storyId", 11}, {"stageId", 4}});
    act(changed, "story.claim", story);
    require(state.at("inventory").at("109") == 3 && state.at("inventory").at("104") == 1);
}
} // namespace

int main() {
    checks();
    patterns();
    transitions();
    campaign();
}
