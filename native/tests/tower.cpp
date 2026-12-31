#include <io/xiaohua/domain/tower.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
const Json empty = Json::object();
const Json first{{"floorId", 1}}, second{{"floorId", 2}};
const Json team{{"floorId", 1}, {"avatarIds", {7}}};
const Json attack{{"skill", "basic"}};
const Json flare{{"skill", "flare"}};
constexpr std::int64_t cycle = 604800;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Tower assertion failed at line " + std::to_string(at.line()));
}

template<typename F>
void reject(std::string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& e) {
        if (code == e.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + e.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json example() {
    auto rules = empty;
    for (auto name : {"combat.json", "tower.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    tower::validate(rules);
    return rules;
}

struct Player {
    Json state{{"inventory", empty}, {"profile", {{"level", 1}}},
               {"world", {{"avatars", {{"7", empty}, {"8", empty}}}}}};
    Json rules = example();
    std::int64_t now = 123;
    Signals signals;
    const Json& saved() const { return state.at("tower"); }
    const Json& active() const { return saved().at("active"); }
    void run(std::string_view action, const Json& args = empty) {
        require(tower::apply(state, action, args, rules, now, false, signals));
    }
    void denied(std::string_view code, std::string_view action, const Json& args = empty,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        const auto count = signals.size();
        reject(code, [&] { run(action, args); }, at);
        require(state == before && signals.size() == count, at);
    }
    void enter(int buff) {
        run("tower.enter");
        run("tower.buff", {{"buffId", buff}});
    }
    void clear_first() {
        run("tower.select", team);
        enter(1);
        run("tower.turn", flare);
        enter(3);
        for (int i = 0; i < 7; ++i) run("tower.turn", attack);
        require(saved().at("last").at("result") == "win");
    }
};

void validation() {
    tower::validate(empty);
    require(tower::catalog(empty).empty());
    const auto rules = example();
    require(tower::catalog(rules) == rules.at("tower"));
    const auto invalid = [&](const char* path, const Json& value, std::string_view code,
                             std::source_location at = std::source_location::current()) {
        auto copy = rules;
        copy[Json::json_pointer(path)] = value;
        reject(code, [&] { tower::validate(copy); }, at);
    };
    invalid("/tower", nullptr, "INVALID_SECTION");
    invalid("/tower/cycleSeconds", 0, "OUT_OF_RANGE");
    invalid("/tower/endsAt", UINT64_MAX, "INVALID_NUMBER");
    invalid("/tower/buffs/1/effect", "give", "INVALID_TOWER_EFFECT");
    invalid("/tower/buffs/1/percent", 100, "OUT_OF_RANGE");
    invalid("/tower/floors/1/requiredStars", 7, "OUT_OF_RANGE");
    invalid("/tower/floors/1/levels/1/encounterId", 999, "UNKNOWN_ENCOUNTER");
    invalid("/tower/floors/1/levels/1/parTurns", 2, "OUT_OF_RANGE");
    invalid("/tower/floors/1/levels/1/minHpPercent", 0, "OUT_OF_RANGE");
    invalid("/tower/floors/1/levels/1/buffIds", {2, 2}, "DUPLICATE_ID");
    invalid("/tower/floors/1/levels/1/buffIds", {99}, "UNKNOWN_TOWER_BUFF");
    invalid("/tower/floors/1/levels/0/rewards", {{"1", 9}}, "INVALID_FIELDS");
    invalid("/tower/floors/1/starRewards/101", INT32_MAX, "STACK_LIMIT");
    invalid("/tower/floors/1/starRewards", empty, "INVALID_ITEMS");
    invalid("/tower/floors/9", empty, "INVALID_TOWER_FLOORS");
    invalid("/economy/slots", 1, "INVENTORY_FULL");
}

void stages() {
    Player p;
    require(!tower::apply(p.state, "tower.win", empty, p.rules, p.now, true, p.signals));
    p.denied("NO_ACTIVE_TOWER", "tower.turn", attack);
    p.denied("REWARD_NOT_READY", "tower.claim", first);
    p.denied("TOWER_FLOOR_LOCKED", "tower.select", second);
    p.denied("EMPTY_TEAM", "tower.select", first);
    p.denied("AVATAR_NOT_OWNED", "tower.select", {{"floorId", 1}, {"avatarIds", {999}}});
    p.denied("DUPLICATE_AVATAR", "tower.select", {{"floorId", 1}, {"avatarIds", {7, 7}}});
    p.run("tower.select", team);
    p.denied("TOWER_ACTIVE", "tower.select", team);
    p.denied("INVALID_TOWER_ENTRY", "tower.enter", {{"entryId", 2}});
    p.denied("INVALID_TOWER_PHASE", "tower.buff", {{"buffId", 1}});
    p.run("tower.enter");
    p.denied("UNKNOWN_TOWER_BUFF", "tower.buff", {{"buffId", 3}});
    p.run("tower.buff", {{"buffId", 1}});
    p.denied("INVALID_TOWER_PHASE", "tower.buff", {{"buffId", 1}});
    require(p.active().at("fight").at("enemies").front().at("hp") == 24);
    p.denied("INVALID_FIELDS", "tower.turn", {{"skill", "basic"}, {"damage", 9999}});
    p.denied("INVALID_COMBAT_ACTOR", "tower.turn", {{"skill", "basic"}, {"avatarId", 8}});
    p.run("tower.turn", flare);
    require(p.active().at("levelIndex") == 2 && p.active().at("levels").front().at("stars") == 3);
    require(p.state.at("inventory").empty() && p.signals.empty());
    p.denied("REWARD_NOT_READY", "tower.claim", first);
    p.run("tower.enter", {{"restart", true}});
    require(p.active().at("levelIndex") == 1 && p.active().at("levels").empty());
    p.run("tower.buff", {{"buffId", 2}});
    require(p.active().at("fight").at("enemies").front().at("attack") == 6);
    p.run("tower.retreat", {{"reconfigure", true}});
    require(p.saved().at("last").at("result") == "retreat" && p.signals.empty());
    p.denied("EMPTY_TEAM", "tower.select", first);
    p.run("tower.select", team);
    p.enter(1);
    for (int i = 0; i < 8; ++i) p.run("tower.turn", {{"skill", "guard"}});
    require(p.saved().at("last").at("result") == "defeat" && p.saved().at("floors").empty());
    require(p.state.at("inventory").empty() && p.signals.empty());
    p.denied("NO_ACTIVE_TOWER", "tower.turn", attack);
}

void settlement() {
    Player p;
    p.clear_first();
    require(p.signals.size() == 1 && p.signals.front().type == "tower.clear" && p.signals.front().id == 1);
    require(p.saved().at("floors").at("1").at("bestStars") == 5);
    require(p.state.at("inventory").empty() && !p.state.contains("combat"));
    p.denied("TOWER_CLAIM_REQUIRED", "tower.select", first);
    p.denied("INVALID_FIELDS", "tower.claim", {{"floorId", 1}, {"items", {{"99", 3}}}});
    p.rules["economy"]["slots"] = 1;
    p.denied("INVENTORY_FULL", "tower.claim", first);
    p.rules["economy"]["slots"] = 4;
    p.run("tower.claim", first);
    p.denied("REWARD_NOT_READY", "tower.claim", first);
    require(p.state.at("inventory") == Json{{"101", 2}, {"110", 1}});
    p.clear_first();
    p.run("tower.claim", first);
    require(p.state.at("inventory") == Json{{"101", 4}, {"110", 1}} && p.signals.size() == 2);
    p.run("tower.select", second);
    p.enter(1);
    p.run("tower.retreat");
}

void improve() {
    Player p;
    p.rules["tower"]["floors"]["1"]["requiredStars"] = 6;
    p.rules["combat"]["encounters"]["2"]["minLevel"] = 2;
    tower::validate(p.rules);
    p.denied("LEVEL_REQUIRED", "tower.select", team);
    p.state["profile"]["level"] = 2;
    p.clear_first();
    p.run("tower.claim", first);
    require(p.state.at("inventory") == Json{{"101", 2}});
    require(!p.saved().at("floors").at("1").contains("starEarnedAt"));

    p.state["world"]["avatars"]["7"]["level"] = 10;
    p.run("tower.select", first);
    p.enter(1);
    p.run("tower.turn", attack);
    p.enter(3);
    for (int i = 0; i < 4; ++i) p.run("tower.turn", attack);
    require(p.saved().at("floors").at("1").at("bestStars") == 6);
    p.run("tower.claim", first);
    require(p.state.at("inventory") == Json{{"101", 4}, {"110", 1}});
    p.run("tower.select", second);
    for (int buff : {1, 3}) {
        p.enter(buff);
        for (int i = 0; i < 4; ++i) p.run("tower.turn", attack);
    }
    p.run("tower.claim", second);
    require(p.signals.size() == 3 && p.signals.back().id == 2);
    require(p.state.at("inventory") == Json{{"101", 7}, {"109", 2}, {"110", 1}});
}

void boundaries() {
    Player p;
    p.now = cycle - 1;
    p.clear_first();
    p.run("tower.select", second);
    p.now = cycle;
    const auto projected = tower::snapshot(p.state, p.rules, p.now);
    require(projected.at("scheduleId") == 2 && projected.at("floors").empty() && !projected.contains("active"));
    p.denied("NO_ACTIVE_TOWER", "tower.enter");
    p.denied("TOWER_FLOOR_LOCKED", "tower.select", second);
    p.denied("TOWER_CLAIM_REQUIRED", "tower.select", team);
    p.run("tower.claim", first);
    p.clear_first();
    p.run("tower.claim", first);
    require(p.state.at("inventory") == Json{{"101", 4}, {"110", 2}});
    --p.now;
    p.denied("CLOCK_ROLLBACK", "tower.select", team);

    Player q;
    q.run("tower.select", team);
    q.enter(1);
    q.run("tower.turn", flare);
    q.rules.clear();
    q.state = Json::parse(q.state.dump());
    q.denied("TOWER_CLOSED", "tower.enter", {{"restart", true}});
    q.enter(3);
    for (int i = 0; i < 7; ++i) q.run("tower.turn", attack);
    q.denied("TOWER_CLOSED", "tower.select", second);
    q.now = cycle;
    q.denied("TOWER_CLOSED", "tower.select", team);
    q.run("tower.claim", first);
    require(q.state.at("inventory") == Json{{"101", 2}, {"110", 1}});
}
} // namespace

int main() {
    try {
        validation();
        stages();
        settlement();
        improve();
        boundaries();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
