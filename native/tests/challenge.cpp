#include <io/xiaohua/domain/challenge.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
using std::string_view;
const Json empty = Json::object();
const Json basic{{"skill", "basic"}}, guard{{"skill", "guard"}};
const Json draft = Json::parse(R"({"difficulty":1,"teams":[[7],[8,9]]})");
const Json first{{"difficulty", 1}};

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Challenge assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (string_view(error.what()) == code) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
}

Json example() {
    Json rules = empty;
    for (auto name : {"combat.json", "challenge.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    challenge::validate(rules);
    return rules;
}

struct Player {
    Json state{{"profile", {{"level", 1}}}, {"inventory", empty},
               {"world", {{"avatars", {{"7", empty}, {"8", empty}, {"9", empty}}}}}};
    Json rules = example();
    std::int64_t now = 100;
    const Json& saved() const { return state.at("challenge"); }
    const Json& active() const { return saved().at("active"); }
    const Json& record() const { return saved().at("records").at("1").at("1"); }
    void run(string_view action, const Json& args = empty) {
        require(challenge::apply(state, action, args, rules, now, false));
    }
    void denied(string_view code, string_view action, const Json& args = empty,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
    void attack(int count) {
        for (int i = 0; i < count; ++i) run("challenge.turn", basic);
    }
};

void validation() {
    challenge::validate(empty);
    require(challenge::catalog(empty).empty());
    const auto config = example();
    require(challenge::catalog(config) == config.at("challenge"));
    auto invalid = [&](const char* path, const Json& value, string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = config;
        copy[Json::json_pointer(path)] = value;
        reject(code, [&] { challenge::validate(copy); }, at);
    };
    invalid("/challenge", Json::array(), "INVALID_SECTION");
    invalid("/challenge/scheduleId", 0, "OUT_OF_RANGE");
    invalid("/challenge/difficulties", empty, "INVALID_CHALLENGE_DIFFICULTIES");
    invalid("/challenge/difficulties/1/maxRetries", 11, "OUT_OF_RANGE");
    invalid("/challenge/difficulties/1/rounds", Json::array(), "INVALID_CHALLENGE_ROUNDS");
    invalid("/challenge/difficulties/1/rounds/0/encounterId", 99, "UNKNOWN_ENCOUNTER");
    invalid("/challenge/difficulties/1/rounds/0/rewards", {{"101", 1}}, "INVALID_FIELDS");
    invalid("/challenge/difficulties/1/firstRewards/110", UINT64_MAX, "INVALID_NUMBER");
}

void teams() {
    Player p;
    require(!challenge::apply(p.state, "challenge.win", empty, p.rules, p.now, true));
    p.denied("NO_ACTIVE_CHALLENGE", "challenge.turn", basic);
    p.denied("EMPTY_TEAM", "challenge.enter", first);
    p.denied("UNKNOWN_CHALLENGE_DIFFICULTY", "challenge.enter", {{"difficulty", 20}});
    p.denied("INVALID_FIELDS", "challenge.enter", {{"difficulty", 1}, {"result", "win"}});
    auto bad = draft;
    bad["teams"][1][0] = 7;
    p.denied("DUPLICATE_AVATAR", "challenge.team", bad);
    bad["teams"][1][0] = 42;
    p.denied("AVATAR_NOT_OWNED", "challenge.enter", bad);
    bad["teams"][1] = Json::array();
    p.denied("INVALID_TEAM_SIZE", "challenge.team", bad);
    bad["teams"].erase(1);
    p.denied("INVALID_CHALLENGE_TEAMS", "challenge.enter", bad);
    p.run("challenge.team", draft);
    require(!p.saved().contains("active") && p.saved().at("draft").at("teams") == draft.at("teams"));
    p.rules["challenge"]["scheduleId"] = 2;
    p.denied("EMPTY_TEAM", "challenge.enter", first);
    p.rules["challenge"]["scheduleId"] = 1;
    for (const auto* other : {"field", "combat", "tower"}) {
        p.state[other]["active"] = empty;
        p.denied("BATTLE_IN_PROGRESS", "challenge.enter", first);
        p.state.erase(other);
    }
    p.rules["combat"]["encounters"]["2"]["minLevel"] = 3;
    p.denied("LEVEL_REQUIRED", "challenge.enter", first);
    p.rules["combat"]["encounters"]["2"].erase("minLevel");
    p.run("challenge.enter", first);
    p.denied("CHALLENGE_ACTIVE", "challenge.team", draft);
    p.denied("INVALID_CHALLENGE_PHASE", "challenge.turn", basic);
    p.denied("DUPLICATE_AVATAR", "challenge.round", {{"roundId", 2}, {"avatarIds", {7}}});
    p.run("challenge.round", {{"roundId", 2}, {"avatarIds", {8}}});
    p.denied("CHALLENGE_TEAM_MISMATCH", "challenge.start", {{"avatarIds", {8}}});
    p.denied("INVALID_NUMBER", "challenge.start", {{"avatarIds", {7.0}}});
    p.run("challenge.start");
    p.denied("INVALID_CHALLENGE_PHASE", "challenge.round", {{"roundId", 1}, {"avatarIds", {9}}});
    p.denied("INVALID_COMBAT_ACTOR", "challenge.turn", {{"skill", "basic"}, {"avatarId", 8}});
    p.denied("INVALID_FIELDS", "challenge.turn", {{"skill", "basic"}, {"damage", 999}});
    p.attack(2);
    require(p.active().at("roundId") == 2 && p.active().at("phase") == "ready");
    p.denied("CHALLENGE_TEAM_MISMATCH", "challenge.round", {{"roundId", 2}, {"avatarIds", {9}}});
    p.run("challenge.round", {{"roundId", 2}, {"avatarIds", {8}}});
    p.rules = empty;
    p.run("challenge.terminate");
    require(p.saved().at("last").at("result") == "terminated" && !p.saved().contains("active"));
    p.denied("REWARD_NOT_READY", "challenge.claim");
    p.denied("CHALLENGE_DISABLED", "challenge.enter", draft);
}

void settlement() {
    Player p;
    p.rules["challenge"]["difficulties"]["1"]["maxRetries"] = 1;
    p.run("challenge.enter", draft);
    p.rules = empty;
    p.run("challenge.start");
    for (int i = 0; i < 8; ++i) p.run("challenge.turn", guard);
    require(p.active().at("phase") == "defeat");
    p.denied("INVALID_CHALLENGE_PHASE", "challenge.start");
    p.denied("CHALLENGE_TEAM_MISMATCH", "challenge.retry", {{"avatarIds", {9}}});
    p.state["world"]["avatars"]["7"]["level"] = 10;
    p.state = Json::parse(p.state.dump());
    p.run("challenge.retry");
    require(p.active().at("fight").at("members").front().at("level") == 1);
    p.attack(2);
    require(p.active().at("results").front().at("turns") == 10);
    p.run("challenge.start");
    p.denied("CHALLENGE_RETRY_LIMIT", "challenge.retry");
    p.attack(9);
    require(!p.saved().contains("active") && !p.state.contains("combat"));
    require(p.record().at("bestTurns") == 19 && p.record().at("clears") == 1);
    require(p.saved().at("pending").at("items") == Json{{"110", 2}} && p.state.at("inventory").empty());
    --p.now;
    p.denied("CLOCK_ROLLBACK", "challenge.claim");
    ++p.now;
    p.rules = example();
    p.rules["challenge"]["difficulties"]["1"]["firstRewards"]["110"] = 99;
    p.denied("CHALLENGE_CLAIM_REQUIRED", "challenge.enter", first);
    p.rules["economy"]["slots"] = 1;
    p.state["inventory"]["100"] = 5;
    p.denied("INVENTORY_FULL", "challenge.claim");
    p.state.at("inventory").clear();
    p.rules = empty;
    p.run("challenge.claim");
    require(p.state.at("inventory") == Json{{"110", 2}} && p.record().contains("claimedAt"));
    p.denied("REWARD_NOT_READY", "challenge.claim");
    p.rules = example();
    p.state["world"]["avatars"]["7"].erase("level");
    p.run("challenge.enter", first);
    p.run("challenge.start");
    p.attack(2);
    p.run("challenge.start");
    p.attack(9);
    require(p.record().at("clears") == 2 && p.record().at("bestTurns") == 11);
    p.denied("REWARD_NOT_READY", "challenge.claim");
    require(p.state.at("inventory") == Json{{"110", 2}});
}
} // namespace

int main() {
    validation();
    teams();
    settlement();
}
