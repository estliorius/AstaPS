#include <io/xiaohua/domain/investigation.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
const Json first{{"investigationId", 1}}, second{{"investigationId", 2}};
const Json daily{{"goalId", 101}}, purchase{{"goalId", 102}};
constexpr std::int64_t day = 86400 - 4 * 3600;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Investigation assertion failed at line " + std::to_string(at.line()));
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
    Json rules = Json::object();
    for (auto name : {"workshop.json", "investigation.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    investigation::validate(rules);
    return rules;
}

struct Player {
    Json state{{"inventory", Json::object()}};
    Json rules = example();
    std::int64_t now = day - 1;
    const Json& chapter(const char* key) const { return state.at("investigation").at("chapters").at(key); }
    void emit(const Signals& signals) { investigation::after(state, signals, rules, now); }
    void run(std::string_view action, const Json& args) {
        require(investigation::apply(state, action, args, rules, now, false));
    }
    void denied(std::string_view code, std::string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
};

void validation() {
    const auto rules = example();
    const auto catalog = investigation::catalog(rules);
    require(catalog.at("monsters").at("1").at("name") == "草编哨兵");
    require(catalog.at("monsters").at("1").at("position") == Json::array({1, 0, 0}));
    require(investigation::catalog(Json::object()).empty());
    auto invalid = [&](const char* path, const Json& value, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = rules;
        copy["investigation"][Json::json_pointer(path)] = value;
        reject(code, [&] { investigation::validate(copy); }, at);
    };
    invalid("/chapters/1/reset", "weekly", "INVALID_REFRESH");
    invalid("/chapters/1/goals/101/target", 2, "INVALID_INVESTIGATION_TARGET");
    invalid("/chapters/1/goals/101/requires", {102}, "CYCLIC_PREREQUISITES");
    invalid("/chapters/1/goals/102/requires", {101, 101}, "INVALID_PREREQUISITES");
    invalid("/chapters/1/goals/102/requires", {201}, "INVALID_PREREQUISITES");
    invalid("/chapters/1/goals/102/signal", "other", "UNKNOWN_INVESTIGATION_SOURCE");
    invalid("/chapters/2/goals/101", Json::object(), "DUPLICATE_INVESTIGATION_GOAL");
    invalid("/chapters/2/goals/202/branch/stageId", 1, "INVALID_INVESTIGATION_BRANCH");
    invalid("/chapters/2/goals/202/branch/choices/3", Json::object(), "INVALID_INVESTIGATION_BRANCH");
    invalid("/chapters/2/goals/202/branch/choices/2/id", 99, "UNKNOWN_INVESTIGATION_SOURCE");
    invalid("/chapters/2/reset", "daily", "INVALID_INVESTIGATION_TARGET");
    invalid("/chapters/2/rewards/110", UINT64_MAX, "INVALID_NUMBER");
    invalid("/monsters/1/slot", 2, "OUT_OF_RANGE");
    invalid("/monsters/1/sceneId", 99, "UNKNOWN_SCENE_ENTITY");
    invalid("/monsters/1/encounterId", 999, "UNKNOWN_ENCOUNTER");
    invalid("/monsters/3", rules.at("investigation").at("monsters").at("1"), "DUPLICATE_INVESTIGATION_MONSTER");
}

void commissions() {
    Player p;
    require(!investigation::apply(p.state, "investigation.progress", daily, p.rules, p.now, true));
    p.denied("INVALID_FIELDS", "investigation.target", {{"goalId", 101}, {"progress", 1}});
    p.denied("REWARD_NOT_READY", "investigation.claim", first);
    p.run("investigation.refresh", Json::object());
    p.emit({{"daily.claim", 1}, {"shop.buy", 11, 2}});
    require(p.chapter("1").at("progress") == 1);
    p.denied("REWARD_NOT_READY", "investigation.target", purchase);
    p.emit({{"shop.buy", 11}, {"shop.buy", 11}, {"shop.buy", 12, 5}});
    require(p.chapter("1").at("goals").at("102").at("progress") == 1);
    p.emit({{"shop.buy", 11, INT32_MAX}});
    require(p.chapter("1").at("completedAt") == p.now);
    p.rules["economy"]["slots"] = 1;
    p.state["inventory"]["9"] = 1;
    p.denied("INVENTORY_FULL", "investigation.claim", first);
    p.state["inventory"].clear();
    p.rules["economy"]["slots"] = 8;
    p.rules["investigation"]["chapters"]["1"]["rewards"]["103"] = 5;
    p.state = Json::parse(p.state.dump());
    p.run("investigation.claim", first);
    p.denied("REWARD_ALREADY_CLAIMED", "investigation.claim", first);
    p.run("investigation.target", purchase);
    p.denied("REWARD_ALREADY_CLAIMED", "investigation.target", purchase);
    require(p.state.at("inventory") == Json{{"102", 1}, {"103", 1}});
    p.now = day;
    p.denied("COMMISSION_EXPIRED", "investigation.target", daily);
    p.run("investigation.refresh", Json::object());
    require(p.chapter("1").at("progress") == 0 && !p.chapter("1").contains("claimedAt"));
    p.emit({{"daily.claim", 1}});
    p.emit({{"shop.buy", 11, 2}});
    p.run("investigation.claim", first);
    require(p.state.at("inventory").at("103") == 6);
    --p.now;
    p.denied("CLOCK_ROLLBACK", "investigation.target", daily);
}

void branches() {
    for (int choice : {1, 2}) {
        Player p;
        p.emit({{"story.claim", 1}});
        require(!p.state.contains("investigation"));
        p.state["stories"]["1"] = {{"claimedAt", p.now}, {"choices", {{"3", choice}}}};
        p.emit({{"story.claim", 1}, {"combat.win", choice}});
        require(p.chapter("2").at("progress") == 1);
        const auto saved = p.state;
        p.emit({{"story.claim", 1}});
        require(p.state == saved);
        p.emit({{"combat.win", 3 - choice}, {"tower.clear", 1}});
        require(p.chapter("2").at("progress") == 1);
        p.emit({{"combat.win", choice}, {"dungeon.clear", 1}});
        require(p.chapter("2").at("progress") == 2);
        ++p.now;
        p.emit({{"tower.clear", 1}});
        p.denied("REWARD_NOT_READY", "investigation.claim", second);
        p.emit({{"dungeon.clear", 1}});
        p.rules.erase("investigation");
        p.run("investigation.claim", second);
        p.run("investigation.target", {{"goalId", 202}});
        require(p.state.at("inventory") == Json{{"105", 1}, {"110", 2}});
    }
}

void codex() {
    Player p;
    auto& fight = p.state["combat"];
    fight["records"]["1"]["wins"] = 5;
    fight["last"] = {{"encounterId", 1}, {"endedAt", p.now}, {"result", "win"},
                     {"defeatedNames", Json::array({Json::array({"retired enemy"})})}};
    p.emit({{"combat.win", 1}});
    require(!p.state.at("investigation").contains("codex"));
    p.state["combat"]["last"]["defeatedNames"][0][0] = "草编哨兵";
    p.emit({{"combat.win", 1}, {"combat.win", 1}});
    p.emit({{"combat.win", 1}});
    require(p.state.at("investigation").at("codex").at("1").at("defeats") == 1);
    p.state["combat"]["records"]["1"]["wins"] = 6;
    p.emit({{"combat.win", 1}});
    require(p.state.at("investigation").at("codex").at("1").at("defeats") == 2);
}
} // namespace

int main() {
    try {
        validation();
        commissions();
        branches();
        codex();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
