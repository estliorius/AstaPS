#include <io/xiaohua/domain/civic.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
using std::string_view;
const Json empty = Json::object(), offer{{"cityId", 1}};
const Json stage{{"cityId", 1}, {"kind", "stage"}, {"id", 1}};
const Json level{{"cityId", 1}, {"kind", "level"}, {"id", 1}};
const Json explore{{"cityId", 1}, {"kind", "explore"}, {"id", 1}};
const Json quest{{"cityId", 1}, {"kind", "quest"}, {"id", 1}};

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Civic assertion at line " + std::to_string(at.line()));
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
    for (auto name : {"world.json", "scenes.json", "civic.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    civic::validate(rules);
    return rules;
}

struct Player {
    Json rules = example();
    Json state{{"inventory", {{"101", 9}}}};
    std::int64_t now = 100;
    const Json& saved() const { return state.at("civic").at("1"); }
    const Json& bag() const { return state.at("inventory"); }
    Json view() const { return civic::inspect(state, rules, 1); }
    void run(string_view action, const Json& args) {
        require(civic::apply(state, action, args, rules, now, false));
    }
    void denied(string_view code, string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
};

void validation() {
    civic::validate(empty);
    require(civic::catalog(empty).empty());
    const auto config = example();
    require(civic::catalog(config).at("1").at("entityIds") == Json::array({11, 12, 13}));
    auto scene = config;
    scene["scenes"]["1"]["entities"]["31"]["storyRole"] = true;
    require(civic::catalog(scene).at("1").at("entityIds") == Json::array({11, 12, 13}));
    auto invalid = [&](const char* path, const Json& value, string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = config;
        copy[Json::json_pointer(path)] = value;
        reject(code, [&] { civic::validate(copy); }, at);
    };
    invalid("/civic", Json::array(), "INVALID_SECTION");
    invalid("/civic/9", config.at("civic").at("1"), "UNKNOWN_SCENE");
    invalid("/civic/1/stages/1/amount", 0, "OUT_OF_RANGE");
    invalid("/civic/1/stages/1/exp", INT32_MAX, "CIVIC_EXP_LIMIT");
    invalid("/civic/1/stages/3/requiresQuest", 99, "UNKNOWN_QUEST");
    invalid("/civic/1/stages/9", empty, "INVALID_CIVIC_TIERS");
    invalid("/civic/1/quests/90", empty, "UNKNOWN_QUEST");
    invalid("/civic/1/explore/2/percent", 50, "INVALID_CIVIC_TIERS");
    invalid("/civic/1/levels/2/threshold", 9, "OUT_OF_RANGE");
    invalid("/civic/1/levels/3/threshold", 999, "OUT_OF_RANGE");
    invalid("/civic/1/levels/1/rewards/109", UINT64_MAX, "INVALID_NUMBER");
    invalid("/civic/1/levels/1/exp", 1, "INVALID_FIELDS");
}

void construction() {
    Player p;
    require(!civic::apply(p.state, "civic.progress", offer, p.rules, p.now, true));
    require(p.view().at("visited") == false && !p.state.contains("civic"));
    p.denied("UNKNOWN_CIVIC_CITY", "civic.offer", {{"cityId", 9}});
    p.denied("WRONG_SCENE", "civic.offer", offer);
    p.denied("SCENE_NOT_VISITED", "civic.claim", stage);
    p.state["scene"] = {{"sceneId", 1}, {"lastAt", p.now}};
    p.denied("INVALID_FIELDS", "civic.offer", {{"cityId", 1}, {"itemId", 11}});
    p.denied("INVALID_FIELDS", "civic.claim", {{"cityId", 1}, {"id", 1}, {"kind", "stage"}, {"exp", 90}});
    p.denied("REWARD_NOT_READY", "civic.claim", stage);
    p.denied("INVALID_CIVIC_KIND", "civic.claim", {{"cityId", 1}, {"id", 1}, {"kind", "extra"}});
    p.denied("CIVIC_OVERPAY", "civic.offer", {{"cityId", 1}, {"count", 3}});
    p.run("civic.offer", {{"cityId", 1}, {"count", 1}});
    require(p.saved().at("paid") == 1 && p.saved().at("level") == 0 && p.bag().at("101") == 8);
    p.state = Json::parse(p.state.dump());
    p.rules["civic"]["1"]["stages"]["1"]["amount"] = 10;
    p.rules["civic"]["1"]["stages"]["1"]["rewards"]["102"] = 9;
    p.denied("CIVIC_OVERPAY", "civic.offer", {{"cityId", 1}, {"count", 2}});
    p.run("civic.offer", offer);
    require(p.saved().at("stage") == 1 && p.saved().at("paid") == 0 && p.bag().at("101") == 7);
    require(p.saved().at("exp") == 10 && p.saved().at("level") == 1);
    p.rules["economy"]["slots"] = 1;
    p.denied("INVENTORY_FULL", "civic.claim", stage);
    p.rules["economy"]["slots"] = 16;
    p.run("civic.claim", stage);
    p.denied("REWARD_ALREADY_CLAIMED", "civic.claim", stage);
    p.run("civic.claim", level);
    require(p.bag().at("102") == 1 && p.bag().at("109") == 1 && p.saved().at("exp") == 10);
    p.run("civic.offer", offer);
    p.denied("PREREQUISITE_NOT_MET", "civic.offer", offer);
    p.state["world"]["quests"]["1"]["completedAt"] = p.now;
    p.state["inventory"]["101"] = 3;
    p.denied("INSUFFICIENT_ITEMS", "civic.offer", offer);
    p.state["inventory"]["101"] = 4;
    p.run("civic.offer", offer);
    require(!p.bag().contains("101") && p.saved().at("stage") == 3);
    p.denied("CIVIC_COMPLETE", "civic.offer", offer);
    p.rules = empty;
    p.run("civic.claim", {{"cityId", 1}, {"id", 3}, {"kind", "stage"}});
    require(p.bag().at("105") == 1);
}

void reputation() {
    Player p;
    p.state["scene"]["sceneId"] = 1;
    require(p.view().at("percent") == 25);
    p.denied("REWARD_NOT_READY", "civic.claim", explore);
    p.denied("REWARD_NOT_READY", "civic.claim", quest);
    p.state["scene"]["entities"]["11"]["usedAt"] = p.now;
    require(p.view().at("percent") == 50);
    p.rules["economy"]["slots"] = 1;
    p.denied("INVENTORY_FULL", "civic.claim", explore);
    require(!p.state.contains("civic"));
    p.rules["economy"]["slots"] = 8;
    p.run("civic.claim", explore);
    p.denied("REWARD_ALREADY_CLAIMED", "civic.claim", explore);
    require(p.saved().at("exp") == 5 && p.saved().at("level") == 0);
    p.rules["scenes"]["1"]["entities"].erase("12");
    p.state["scene"]["entities"]["13"]["usedAt"] = p.now;
    require(p.view().at("percent") == 75);
    p.state["world"]["quests"]["1"]["completedAt"] = p.now;
    p.state["scene"]["visited"]["1"] = true;
    p.state["scene"]["sceneId"] = 2;
    p.denied("WRONG_SCENE", "civic.offer", offer);
    p.run("civic.claim", quest);
    require(p.saved().at("level") == 1 && p.saved().at("exp") == 15);
    require(p.view().at("ready").at("level") == Json::array({1}));
    p.denied("REWARD_ALREADY_CLAIMED", "civic.claim", quest);
    --p.now;
    p.denied("CLOCK_ROLLBACK", "civic.claim", level);
}
} // namespace

int main() {
    validation();
    construction();
    reputation();
}
