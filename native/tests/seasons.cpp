#include <io/xiaohua/domain/seasons.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
const Json first{{"seasonId", 1}};
const Json daily{{"seasonId", 1}, {"taskId", 1}};
const Json shopping{{"seasonId", 1}, {"taskId", 2}};
const Json weekly{{"seasonId", 1}, {"taskId", 3}};
const Json patrol{{"seasonId", 1}, {"taskId", 4}};
const Json tier{{"seasonId", 1}, {"tierId", 1}};
constexpr std::int64_t day = 86400 - 4 * 3600, week = 4 * 86400 - 4 * 3600;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Season assertion failed at line " + std::to_string(at.line()));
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
    for (auto name : {"workshop.json", "seasons.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    seasons::validate(rules);
    return rules;
}

struct Player {
    Json state{{"inventory", Json::object()}};
    Json rules = example();
    std::int64_t now = 100;
    Json& config() { return rules.at("seasons").at("1"); }
    const Json& saved() const { return state.at("seasons").at("1"); }
    void run(std::string_view action, const Json& input) {
        require(seasons::apply(state, action, input, rules, now, false));
    }
    void denied(std::string_view code, std::string_view action, const Json& input,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, input); }, at);
        require(state == before, at);
    }
    void emit(const Signals& signals) { seasons::after(state, signals, rules, now); }
};

void validation() {
    const auto rules = example();
    require(seasons::catalog(rules) == rules.at("seasons"));
    seasons::validate(Json::object());
    require(seasons::catalog(Json::object()).empty());
    auto invalid = [&](const char* path, const Json& value, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = rules;
        copy["seasons"][Json::json_pointer(path)] = value;
        reject(code, [&] { seasons::validate(copy); }, at);
    };
    invalid("/01", Json::object(), "INVALID_ID");
    invalid("/1/endsAt", 1, "INVALID_SEASON_WINDOW");
    invalid("/1/startsAt", UINT64_MAX, "INVALID_NUMBER");
    invalid("/1/claimUntil", 100, "OUT_OF_RANGE");
    invalid("/2", rules.at("seasons").at("1"), "OVERLAPPING_SEASONS");
    invalid("/1/weeklyCap", 101, "OUT_OF_RANGE");
    invalid("/1/tasks/1/signal", "season.progress", "UNKNOWN_SEASON_SOURCE");
    invalid("/1/tasks/1/target", 2, "INVALID_SEASON_TARGET");
    invalid("/1/tasks/2/id", 999, "UNKNOWN_SEASON_SOURCE");
    invalid("/1/tasks/2/reset", "hourly", "INVALID_REFRESH");
    invalid("/1/tiers/1/points", 30, "INVALID_SEASON_THRESHOLD");
    invalid("/1/tiers/2/plans/3", {{"42", 1}}, "INVALID_SEASON_PLANS");
    invalid("/1/tiers/1/plans/1/101", -1, "OUT_OF_RANGE");
    std::int64_t dailyMax = 0;
    for (const auto& task : rules.at("seasons").at("1").at("tasks"))
        if (task.at("reset") == "daily") dailyMax += task.at("points").get<std::int64_t>();
    auto boundary = rules;
    boundary["seasons"]["1"]["milestones"]["2"]["points"] = dailyMax;
    seasons::validate(boundary);
    invalid("/1/milestones/2/points", dailyMax + 1, "INVALID_SEASON_THRESHOLD");
    invalid("/1/milestones/2/points", 10, "INVALID_SEASON_THRESHOLD");
    invalid("/1/paid", true, "INVALID_FIELDS");
}

void grants() {
    Player p;
    p.emit({{"shop.buy", 12}});
    require(!p.state.contains("seasons"));
    require(!seasons::apply(p.state, "season.progress", daily, p.rules, p.now, true));
    p.denied("INVALID_FIELDS", "season.tier", {{"seasonId", 1}, {"tierId", 1}, {"rewards", {{"1", 50}}}});
    p.denied("REWARD_NOT_READY", "season.task", daily);
    p.denied("REWARD_NOT_READY", "season.tier", tier);
    p.denied("UNKNOWN_SEASON_PLAN", "season.plan", {{"seasonId", 1}, {"planId", 9}});
    p.emit({{"daily.claim", 1}, {"shop.buy", 11, INT32_MAX}});
    require(p.saved().at("tasks").at("2").at("progress") == 2);
    p.run("season.task", daily);
    p.run("season.task", shopping);
    p.denied("REWARD_ALREADY_CLAIMED", "season.task", daily);
    p.run("season.plan", {{"seasonId", 1}, {"planId", 2}, {"noRemind", true}});
    p.denied("SEASON_PLAN_MISMATCH", "season.tier", {{"seasonId", 1}, {"tierId", 1}, {"planId", 1}});
    p.rules["economy"]["slots"] = 1;
    p.denied("INVENTORY_FULL", "season.milestones", first);
    p.state["inventory"]["7"] = 1;
    p.denied("INVENTORY_FULL", "season.tier", tier);
    p.state["inventory"].clear();
    p.config()["tiers"]["1"]["plans"]["2"]["102"] = 99;
    p.state = Json::parse(p.state.dump());
    p.run("season.tier", tier);
    p.run("season.plan", {{"seasonId", 1}, {"planId", 1}});
    p.denied("REWARD_ALREADY_CLAIMED", "season.tier", tier);
    require(p.saved().at("tiers").at("1").at("planId") == 2);
    require(p.state.at("inventory") == Json{{"102", 1}});
    p.rules["economy"]["slots"] = 2;
    p.run("season.milestones", first);
    p.denied("REWARD_NOT_READY", "season.milestones", first);
    require(p.state.at("inventory") == Json{{"101", 1}, {"102", 2}});
}

void rollover() {
    Player p;
    p.now = day - 1;
    p.emit({{"daily.claim", 1}, {"dungeon.clear", 1}, {"combat.win", 1}});
    p.run("season.task", daily);
    p.run("season.task", patrol);
    p.now = day;
    auto projected = seasons::snapshot(p.state, p.rules.at("seasons"), 1, p.now);
    require(projected.at("daily").at("score") == 0 && p.saved().at("daily").at("score") == 10);
    p.denied("REWARD_NOT_READY", "season.task", daily);
    p.denied("REWARD_NOT_READY", "season.milestones", first);
    p.emit({{"combat.win", 1}});
    p.run("season.task", weekly);
    require(p.saved().at("score") == 60 && p.saved().at("tasks").at("3").at("credited") == 20);
    p.emit({{"daily.claim", 1}});
    p.run("season.task", daily);
    require(p.saved().at("score") == 60 && p.saved().at("daily").at("score") == 10);
    p.now = week;
    p.denied("REWARD_ALREADY_CLAIMED", "season.task", patrol);
    p.denied("REWARD_NOT_READY", "season.task", weekly);
    p.emit({{"combat.win", 1, 2}, {"shop.buy", 11, 2}, {"daily.claim", 1}});
    p.run("season.task", weekly);
    p.run("season.task", shopping);
    p.run("season.task", daily);
    require(p.saved().at("score") == 100 && p.saved().at("weekly").at("score") == 40);
    --p.now;
    p.denied("CLOCK_ROLLBACK", "season.view", first);
}

void deadlines() {
    Player p;
    p.config()["startsAt"] = 100;
    p.config()["endsAt"] = day;
    p.config()["claimUntil"] = day + 10;
    auto next = p.config();
    next["startsAt"] = day + 10;
    next["endsAt"] = day + 1000;
    next.erase("claimUntil");
    p.rules["seasons"]["2"] = next;
    seasons::validate(p.rules);
    p.now = 99;
    p.denied("SEASON_CLOSED", "season.view", first);
    p.emit({{"daily.claim", 1}});
    require(!p.state.contains("seasons"));
    p.now = 100;
    p.emit({{"daily.claim", 1}});
    p.now = day;
    p.emit({{"shop.buy", 11, 2}});
    p.denied("REWARD_NOT_READY", "season.task", shopping);
    p.run("season.task", daily);
    p.run("season.milestones", first);
    p.now += 10;
    p.denied("SEASON_CLOSED", "season.tier", tier);
    p.run("season.view", {{"seasonId", 2}});
    require(p.state.at("seasons").at("2").at("score") == 0);
    p.rules.erase("seasons");
    p.denied("UNKNOWN_SEASON", "season.task", daily);
}
} // namespace

int main() {
    try {
        validation();
        grants();
        rollover();
        deadlines();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
