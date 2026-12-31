#include <io/xiaohua/domain/combat.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location location = std::source_location::current()) {
    if (!ok) throw std::runtime_error("combat assertion at line " + std::to_string(location.line()));
}

template<class F> void rejects(F action, std::string_view expected) {
    try {
        action();
    } catch (const Error& error) {
        if (error.what() != expected) throw;
        return;
    }
    throw std::runtime_error("combat operation unexpectedly accepted");
}

const Json first{{"encounterId", 1}};
const Json second{{"encounterId", 2}};
const Json basic{{"skill", "basic"}};
const Json flare{{"skill", "flare"}};
const Json guard{{"skill", "guard"}};
const Json mend{{"skill", "mend"}};

struct Sample {
    Json state = Json::parse(R"({
        "profile":{"level":1},"inventory":{},"world":{
            "avatars":{"7":{"obtainedAt":1},"8":{"level":2}},
            "activeTeamId":1,"teams":{"1":{"avatarIds":[7]}}
        }
    })");
    Json rules;
    std::int64_t now = 500;
    Signals signals;

    Sample() {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/combat.json");
        rules = Json::parse(file);
        combat::validate(rules);
    }

    Json& active() { return state.at("combat").at("active"); }
    Json& record() { return state.at("combat").at("records").at("1"); }
    Json& last() { return state.at("combat").at("last"); }
    Json& encounter() { return rules.at("combat").at("encounters").at("1"); }

    void run(std::string_view name, const Json& args) {
        require(combat::apply(state, name, args, rules, now, false, signals));
    }
    void denied(std::string_view name, const Json& args, std::string_view error) {
        const auto before = state;
        const auto count = signals.size();
        rejects([&] { run(name, args); }, error);
        require(before == state && count == signals.size());
    }
    void turn(const Json& args = basic) { run("combat.turn", args); }
    void win() {
        run("combat.start", first);
        turn();
        turn();
    }
};

void validation() {
    Sample s;
    combat::validate(Json::object());
    require(combat::catalog(s.rules) == s.rules.at("combat"));
    require(!combat::apply(s.state, "combat.win", first, s.rules, s.now, true, s.signals));
    auto invalid = [&](const std::string& path, const Json& value, std::string_view error) {
        auto changed = s.rules;
        changed[Json::json_pointer("/combat/encounters/" + path)] = value;
        rejects([&] { combat::validate(changed); }, error);
    };
    invalid("01", s.encounter(), "INVALID_ID");
    invalid("1/turnLimit", 201, "OUT_OF_RANGE");
    invalid("2/turnLimit", 1, "OUT_OF_RANGE");
    invalid("1/waves", Json::array(), "INVALID_COMBAT_LIST");
    invalid("1/waves/0", Json::array(), "INVALID_COMBAT_LIST");
    invalid("1/waves/0/0/hp", 1.5, "INVALID_NUMBER");
    invalid("1/waves/0/0/attack", UINT64_MAX, "INVALID_NUMBER");
    invalid("1/waves/0/0/chargeEvery", 1, "OUT_OF_RANGE");
    invalid("1/waves/0/0/defense", -1, "OUT_OF_RANGE");
    invalid("1/waves/0/0/secret", 1, "INVALID_FIELDS");
    invalid("1/firstRewards/101", INT32_MAX, "STACK_LIMIT");
    invalid("1/rewards", Json::object(), "INVALID_ITEMS");
    invalid("1/name", "  ", "EMPTY_TEXT");
    s.denied("combat.turn", basic, "NO_ACTIVE_COMBAT");
    s.denied("combat.start", {{"encounterId", 1}, {"avatarId", 9}}, "AVATAR_NOT_OWNED");
    s.denied("combat.start", {{"encounterId", 1}, {"attack", 9999}}, "INVALID_FIELDS");
    s.denied("combat.start", {{"encounterId", 3}}, "LEVEL_REQUIRED");
    s.denied("combat.start", {{"encounterId", 4}}, "UNKNOWN_ENCOUNTER");
    s.now = -1;
    s.denied("combat.start", first, "INVALID_TIME");
    s.now = 0;
    s.state.erase("world");
    s.denied("combat.start", first, "EMPTY_TEAM");
}

void lifecycle() {
    Sample s;
    const auto original = s.state.at("world");
    s.run("combat.start", first);
    s.denied("combat.start", second, "COMBAT_ACTIVE");
    s.denied("combat.turn", {{"skill", "basic"}, {"win", true}}, "INVALID_FIELDS");
    s.denied("combat.turn", {{"skill", "basic"}, {"damage", 100}}, "INVALID_FIELDS");
    s.denied("combat.turn", {{"skill", "basic"}, {"avatarId", 8}}, "INVALID_COMBAT_ACTOR");
    s.denied("combat.turn", {{"skill", "instant"}}, "UNKNOWN_COMBAT_SKILL");
    s.denied("combat.turn", {{"skill", "guard"}, {"target", 1}}, "INVALID_COMBAT_TARGET");
    s.denied("combat.turn", {{"skill", "basic"}, {"target", 0}}, "OUT_OF_RANGE");
    s.turn();
    require(s.active().at("members").front().at("hp") == 91);
    require(s.active().at("enemies").front().at("hp") == 14);
    require(s.signals.empty());
    s.now--;
    s.denied("combat.turn", basic, "CLOCK_ROLLBACK");
    s.now++;
    const auto rules = s.rules;
    s.rules = Json::object();
    s.state = Json::parse(s.state.dump());
    s.turn();
    require(s.last().at("result") == "win" && s.record().at("bestTurns") == 2);
    require(s.signals.size() == 1 && s.signals.front().type == "combat.win" && s.signals.front().id == 1);
    require(s.state.at("inventory") == Json({{"101", 2}, {"102", 1}}));
    require(s.state.at("world") == original);
    s.denied("combat.turn", basic, "NO_ACTIVE_COMBAT");
    s.denied("combat.claim", first, "REWARD_NOT_READY");
    s.rules = rules;
    s.win();
    require(s.state.at("inventory") == Json({{"101", 4}, {"102", 1}}));
    require(s.record().at("wins") == 2);
    s.run("combat.start", first);
    s.run("combat.retreat", Json::object());
    require(s.last().at("result") == "retreat" && s.signals.size() == 2);
    require(s.record().at("defeats") == 0);
    s.denied("combat.retreat", Json::object(), "NO_ACTIVE_COMBAT");
}

void waves_and_skills() {
    Sample s;
    s.state["world"]["teams"]["1"]["avatarIds"] = {7, 8};
    s.run("combat.start", second);
    s.turn({{"skill", "flare"}, {"target", 2}});
    require(s.active().at("enemies").at(1).at("hp") == 0);
    require(s.active().at("members").front().at("hp") == 93);
    s.denied("combat.turn", flare, "SKILL_COOLDOWN");
    s.denied("combat.turn", {{"skill", "basic"}, {"target", 2}}, "INVALID_COMBAT_TARGET");
    s.turn({{"skill", "flare"}, {"avatarId", 8}});
    require(s.active().at("wave") == 2 && s.active().at("turn") == 2);
    require(s.active().at("members").at(1).at("hp") == 108 && s.signals.empty());
    s.turn(mend);
    require(s.active().at("members").front().at("hp") == 86);
    s.denied("combat.turn", mend, "SKILL_COOLDOWN");
    s.turn(flare);
    require(s.active().at("enemies").front().at("burn") == 1);
    require(s.active().at("members").front().at("hp") == 58);
    require(s.active().at("log").back().at("kind") == "charge");
    s.turn(guard);
    require(s.active().at("members").front().at("hp") == 51);
    require(s.active().at("enemies").front().at("hp") == 42);
    s.turn();
    s.turn(flare);
    require(s.last().at("result") == "win" && s.last().at("turn") == 7);
    require(s.signals.size() == 1 && s.signals.front().id == 2);
    require(s.state.at("inventory") == Json({{"101", 5}, {"103", 1}}));
}

void defeat() {
    Sample s;
    s.encounter()["turnLimit"] = 1;
    s.run("combat.start", first);
    s.turn();
    require(s.last().at("result") == "defeat" && s.record().at("defeats") == 1);
    require(s.signals.size() == 1 && s.signals.front().type == "combat.defeat");
    require(s.state.at("inventory").empty());
    s.encounter()["turnLimit"] = 2;
    s.encounter()["waves"][0][0]["attack"] = 105;
    s.state["world"]["teams"]["1"]["avatarIds"] = {7, 8};
    s.run("combat.start", first);
    s.turn();
    s.denied("combat.turn", {{"avatarId", 7}, {"skill", "basic"}}, "INVALID_COMBAT_ACTOR");
    s.turn();
    require(s.last().at("result") == "win" && s.state.at("inventory").at("102") == 1);
    s.run("combat.start", {{"encounterId", 1}, {"avatarId", 7}});
    s.turn();
    require(s.record().at("defeats") == 2 && s.record().at("wins") == 1);
    require(s.signals.back().type == "combat.defeat" && s.signals.size() == 3);
}

void capacity() {
    Sample s;
    s.rules["economy"] = {{"slots", 2}, {"stackLimit", 3}};
    s.state["inventory"]["3"] = 1;
    s.win();
    require(s.record().at("pendingRewards") == Json({{"101", 2}, {"102", 1}}));
    require(s.state.at("inventory") == Json({{"3", 1}}));
    s.denied("combat.start", first, "COMBAT_CLAIM_REQUIRED");
    s.denied("combat.claim", first, "INVENTORY_FULL");
    s.state["inventory"] = {{"101", 2}};
    s.denied("combat.claim", first, "STACK_LIMIT");
    s.rules = Json::object();
    s.state["inventory"] = Json::object();
    s.run("combat.claim", first);
    require(s.state.at("inventory") == Json({{"101", 2}, {"102", 1}}));
    s.denied("combat.claim", first, "REWARD_NOT_READY");
    require(s.signals.size() == 1);
}

void snapshots() {
    Sample s;
    s.state["equipment"]["items"]["1"] = {{"avatarId", 8}, {"level", 5}, {"slot", 1}};
    s.state["equipment"]["items"]["2"] = {{"avatarId", 7}, {"level", 2}, {"slot", 1}};
    s.encounter()["turnLimit"] = 200;
    s.encounter()["waves"][0][0]["attack"] = 1;
    s.run("combat.start", {{"encounterId", 1}, {"avatarId", 8}});
    require(s.active().at("members").front().at("attack") == 25);
    s.state.erase("equipment");
    s.state["world"]["avatars"]["8"]["level"] = 10;
    for (int i = 0; i < 20; ++i) s.turn(guard);
    require(s.active().at("members").front().at("hp") == 103);
    require(s.active().at("members").front().at("attack") == 25);
    require(s.active().at("log").size() == 32 && s.active().at("log").front().at("turn") == 5);
    s.active()["members"][0]["attack"] = 500;
    s.denied("combat.turn", basic, "INVALID_COMBAT_STATE");
    s.active()["members"][0]["attack"] = 25;
    s.active()["enemies"][0]["hp"] = 0;
    s.denied("combat.turn", basic, "INVALID_COMBAT_STATE");
    s.active()["enemies"][0]["hp"] = UINT64_MAX;
    s.denied("combat.turn", basic, "INVALID_NUMBER");
}

void growth() {
    Sample s;
    s.state["world"]["teams"]["1"]["avatarIds"] = {7, 8};
    auto& heroes = s.state["world"]["avatars"];
    heroes["7"]["skillLevelMap"] = {{"701", 3}, {"702", 2}};
    heroes["7"]["talentIdList"] = {7101, 7102};
    heroes["8"]["skillLevelMap"] = {{"701", 1}};
    s.state["equipment"]["items"] = Json::parse(R"({
        "1":{"avatarId":7,"level":2,"slot":1},
        "2":{"avatarId":7,"level":3,"slot":2},
        "3":{"avatarId":0,"level":9,"slot":3},
        "4":{"avatarId":8,"level":1,"slot":1}
    })");
    s.state["gear"]["items"] = Json::parse(R"({
        "1":{"promotion":1,"refinement":1},
        "2":{"promotion":1,"favorite":true},
        "3":{"promotion":10,"refinement":10}
    })");
    s.run("combat.start", first);
    const auto hero = s.active().at("members").front();
    require(hero.at("gear") == 5 && hero.at("attack") == 30 && hero.at("defense") == 6 && hero.at("hp") == 135);
    require(hero.at("growth") == Json{{"promotion", 2}, {"refinement", 1}, {"skills", 3}, {"talents", 2}});
    const auto other = s.active().at("members").back();
    require(!other.contains("growth") && other.at("gear") == 1 && other.at("attack") == 21);

    // Tower selection uses the local avatar ID as actor. Rooms remap the
    // same snapshot to a UID, without looking up the UID's training instead.
    const auto tower = combat::party_member(s.state, 7, 7);
    require(tower == hero && combat::party_member(s.state, 7, 7) == tower);
    const auto guest = combat::party_member(s.state, 77, 7);
    auto room = combat::party_start(s.encounter(), 1, Json::array({guest}), s.now);
    require(guest.at("growth") == hero.at("growth") && guest.at("avatarId") == 77);
    require(combat::party_turn(room, 77, basic, s.now).empty());
    require(room.at("members").front().at("hp") == 132 && room.at("enemies").front().at("hp") == 2);

    s.state.erase("gear");
    s.state.erase("equipment");
    s.state["world"]["avatars"]["7"] = Json::object();
    s.state = Json::parse(s.state.dump());
    s.turn();
    require(s.active().at("members").front().at("attack") == 30);
    require(s.active().at("members").front().at("hp") == 132);
    s.turn();
    s.run("combat.start", first);
    require(!s.active().at("members").front().contains("growth"));
    require(s.active().at("members").front().at("attack") == 18);
    // No retroactive upgrade to a legacy snapshot.
    s.state["world"]["avatars"]["7"]["skillLevelMap"] = {{"701", 9}};
    s.turn();
    require(s.active().at("enemies").front().at("hp") == 14);
}

void growth_limits() {
    Sample s;
    auto& avatar = s.state["world"]["avatars"]["7"];
    avatar["skillLevelMap"]["701"] = UINT64_MAX;
    s.denied("combat.start", first, "INVALID_NUMBER");
    avatar["skillLevelMap"]["701"] = 255;
    avatar["talentIdList"] = {1, 1};
    s.denied("combat.start", first, "INVALID_TRAINING_HISTORY");
    avatar["talentIdList"] = Json::array();
    for (int i = 1; i <= 64; ++i) avatar["talentIdList"].push_back(i);
    for (int i = 1; i <= 2; ++i) {
        auto key = std::to_string(i);
        s.state["equipment"]["items"][key] = {{"avatarId", 7}, {"level", 1}, {"slot", i}};
        s.state["gear"]["items"][key] = {{"promotion", 16}, {"refinement", 16}};
    }
    s.state["equipment"]["items"]["2"]["slot"] = 1;
    s.denied("combat.start", first, "DUPLICATE_EQUIPMENT_SLOT");
    s.state["equipment"]["items"]["2"]["slot"] = 2;
    s.state["gear"]["items"]["2"]["promotion"] = 17;
    s.denied("combat.start", first, "OUT_OF_RANGE");
    s.state["gear"]["items"]["2"]["promotion"] = 16;
    s.run("combat.start", first);
    auto& member = s.active()["members"][0];
    require(member.at("attack") == 100 && member.at("defense") == 33 && member.at("maxHp") == 266);
    member["growth"]["skills"] = 33;
    s.denied("combat.turn", basic, "OUT_OF_RANGE");
    member["growth"]["skills"] = 31;
    s.denied("combat.turn", basic, "INVALID_COMBAT_STATE");
    member["growth"]["skills"] = 32;
    member["growth"]["promotion"] = 16.0;
    s.denied("combat.turn", basic, "INVALID_NUMBER");
}

void party() {
    Sample a, b;
    b.state["equipment"]["items"]["1"] = {{"avatarId", 7}, {"level", 2}, {"slot", 1}};
    const auto leader = combat::party_member(a.state, 100, 7);
    const auto guest = combat::party_member(b.state, 101, 7);
    require(leader.at("avatarId") == 100 && guest.at("avatarId") == 101);
    require(leader.at("attack") == 18 && guest.at("attack") == 20);
    rejects([&] { combat::party_member(a.state, 100, 9); }, "AVATAR_NOT_OWNED");
    rejects([&] { combat::party_member(a.state, 0, 7); }, "INVALID_ID");
    rejects([&] { combat::party_start(a.encounter(), 1, Json::array({leader, leader}), a.now); }, "DUPLICATE_AVATAR");
    rejects([&] { combat::party_start(a.encounter(), 1, Json::array(), a.now); }, "INVALID_COMBAT_LIST");
    auto altered = leader;
    altered["hp"] = 1;
    rejects([&] { combat::party_start(a.encounter(), 1, Json::array({altered}), a.now); }, "INVALID_COMBAT_STATE");
    auto fight = combat::party_start(a.encounter(), 1, Json::array({leader, guest}), a.now);
    require(fight.at("rewards").empty());
    const auto initial = fight;
    const Json spoof{{"skill", "basic"}, {"avatarId", 101}};
    rejects([&] { combat::party_turn(fight, 100, spoof, a.now); }, "INVALID_FIELDS");
    rejects([&] { combat::party_turn(fight, 7, basic, a.now); }, "INVALID_COMBAT_ACTOR");
    rejects([&] { combat::party_turn(fight, 100, basic, a.now - 1); }, "CLOCK_ROLLBACK");
    const Json miss{{"skill", "flare"}, {"target", 2}};
    rejects([&] { combat::party_turn(fight, 100, miss, a.now); }, "OUT_OF_RANGE");
    require(fight == initial);
    require(combat::party_turn(fight, 100, basic, a.now).empty());
    require(fight.at("members").front().at("hp") == 91);
    fight = Json::parse(fight.dump());
    require(combat::party_turn(fight, 101, basic, a.now + 1) == "win");
    require(fight.at("log").back().at("avatarId") == 101);
    rejects([&] { combat::party_turn(fight, 101, basic, a.now + 2); }, "INVALID_COMBAT_STATE");
    a.encounter()["waves"][0][0]["attack"] = 200;
    fight = combat::party_start(a.encounter(), 1, Json::array({leader, guest}), a.now);
    require(combat::party_turn(fight, 101, guard, a.now).empty());
    require(combat::party_turn(fight, 101, guard, a.now).empty());
    rejects([&] { combat::party_turn(fight, 101, basic, a.now); }, "INVALID_COMBAT_ACTOR");
    require(combat::party_turn(fight, 100, basic, a.now) == "defeat");
}
} // namespace

int main() {
    validation();
    lifecycle();
    waves_and_skills();
    defeat();
    capacity();
    snapshots();
    growth();
    growth_limits();
    party();
}
