#include <io/xiaohua/domain/stories.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Story test failed at line " + std::to_string(at.line()));
}

template<typename F>
void reject(std::string_view expected, F&& run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (expected == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json example() {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    auto rules = Json::object();
    for (auto name : {"scenes.json", "combat.json", "dungeons.json", "devices.json", "bargains.json", "field.json", "resonance.json", "facilities.json", "transit.json", "fireworks.json", "sculpture.json", "beacons.json", "stories.json"}) {
        std::ifstream file(root / "examples" / name);
        require(file.good());
        rules.update(Json::parse(file));
    }
    stories::validate(rules);
    return rules;
}

const Json first = {{"storyId", 1}}, second = {{"storyId", 2}};
const Json ferry = {{"storyId", 1}, {"stageId", 3}, {"choiceId", 1}};
const Json fishing = {{"storyId", 1}, {"stageId", 3}, {"choiceId", 2}};

struct Player {
    Json rules = example();
    Json state = {{"inventory", Json::object()}};
    std::int64_t now = 123;

    void run(std::string_view action, const Json& args) {
        require(stories::apply(state, action, args, rules, now, false));
    }

    void denied(std::string_view code, std::string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }

    void emit(const Signals& signals) { stories::after(state, signals, rules, now); }
    const Json& record() const { return state.at("stories").at("1"); }
};

void validation() {
    const auto empty = Json::object();
    stories::validate(empty);
    require(stories::catalog(empty) == empty);
    const auto original = example();
    require(stories::catalog(original) == original.at("stories"));
    auto invalid = [&](const char* path, const Json& bad, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto rules = original;
        rules[Json::json_pointer(path)] = bad;
        reject(code, [&] { stories::validate(rules); }, at);
    };
    invalid("/stories", nullptr, "INVALID_SECTION");
    invalid("/stories/01", empty, "INVALID_ID");
    invalid("/stories/1/start", 6, "INVALID_STORY_START");
    invalid("/stories/1/start", 8, "INVALID_STORY_START");
    invalid("/stories/1/title", "", "EMPTY_TEXT");
    invalid("/stories/1/stages/1/next", 8, "UNKNOWN_STORY_STAGE");
    invalid("/stories/1/stages/1/target", 0, "OUT_OF_RANGE");
    invalid("/stories/1/stages/1/target", 2, "INVALID_STORY_HISTORY");
    invalid("/stories/1/stages/2/id", 99, "UNKNOWN_STORY_SOURCE");
    invalid("/stories/1/stages/3/speaker", true, "INVALID_TEXT");
    invalid("/stories/1/stages/3/choices", empty, "INVALID_STORY_CHOICES");
    invalid("/stories/1/stages/3/choices/1", {{"next", 4}}, "MISSING_FIELD");
    invalid("/stories/1/stages/3/choices/1/next", 5, "UNREACHABLE_STORY_STAGE");
    invalid("/stories/1/stages/4/signal", "story.progress", "UNKNOWN_STORY_SIGNAL");
    invalid("/stories/1/stages/4/retroactive", true, "INVALID_STORY_HISTORY");
    invalid("/stories/1/stages/4/id", 999, "UNKNOWN_STORY_SOURCE");
    invalid("/stories/1/stages/6/rewards/101", UINT64_MAX, "INVALID_NUMBER");
    invalid("/stories/1/stages/7/next", 3, "INVALID_FIELDS");
    invalid("/stories/1/requires", {2}, "CYCLIC_PREREQUISITES");
    invalid("/stories/2/requires", {1, 1}, "INVALID_PREREQUISITES");
    invalid("/stories/2/requires", {999}, "INVALID_PREREQUISITES");
    invalid("/stories/2/stages/1/id", 999, "UNKNOWN_STORY_SOURCE");
    invalid("/stories/3/stages/1/cost", empty, "INVALID_ITEMS");
    invalid("/stories/3/stages/1/cost/101", 1.5, "INVALID_NUMBER");
    invalid("/stories/3/stages/1/regionId", 72, "UNKNOWN_STORY_REGION");
    invalid("/stories/3/stages/1/next", 9, "UNKNOWN_STORY_STAGE");
    invalid("/stories/3/stages/2", original.at("stories").at("3").at("stages").at("1"),
            "DUPLICATE_STORY_DELIVERY");
    invalid("/dungeons/1/requiresStory", 2, "CYCLIC_STORY_DUNGEON");
    invalid("/dungeons/4/requiresStory", 5, "CYCLIC_STORY_DUNGEON");
    invalid("/dungeons/5/requiresStory", 10, "CYCLIC_STORY_DUNGEON");
    invalid("/stories/5/stages/2/id", 1, "UNKNOWN_STORY_SOURCE");
    invalid("/stories/2/stages/2", original.at("stories").at("2").at("stages").at("1"), "CYCLIC_STORY");

    auto rules = original;
    rules["dungeons"]["1"]["requiresStory"] = 1;
    stories::validate(rules);
    rules["stories"]["3"] = rules.at("stories").at("1");
    rules["stories"]["3"]["requires"] = {2};
    rules["dungeons"]["1"]["requiresStory"] = 3;
    reject("CYCLIC_STORY_DUNGEON", [&] { stories::validate(rules); });
    rules = original;
    rules["world"]["quests"]["1"] = rules["world"]["achievements"]["1"] = empty;
    rules["world"]["scenes"]["3"]["points"]["1"] = empty;
    for (auto table : {"shop", "usable", "recipes", "daily"}) rules["economy"][table]["1"] = 1;
    auto& stage = rules["stories"]["2"]["stages"]["1"];
    for (auto signal : {"daily.claim", "quest.claim", "achievement.claim", "waypoint.teleport",
                        "shop.buy", "craft", "item.use", "scene.flag"}) {
        stage["signal"] = signal;
        stage["id"] = stage["signal"] == "scene.flag" ? 101 : 1;
        stories::validate(rules);
        stage["id"] = 999;
        reject("UNKNOWN_STORY_SOURCE", [&] { stories::validate(rules); });
    }
    stage["id"] = 101;
    stage["target"] = 2;
    reject("INVALID_STORY_TARGET", [&] { stories::validate(rules); });
}

void branching() {
    Player p;
    p.emit({{"scene.enter", 1}});
    require(!p.state.contains("stories"));
    for (bool admin : {false, true})
        require(!stories::apply(p.state, "story.progress", first, p.rules, 123, admin));
    p.denied("INVALID_FIELDS", "story.start", {{"storyId", 1}, {"stageId", 6}});
    p.denied("STORY_NOT_STARTED", "story.claim", first);
    p.denied("PREREQUISITE_NOT_MET", "story.start", second);
    p.run("story.start", first);
    p.denied("REWARD_NOT_READY", "story.claim", first);
    p.denied("NOT_STORY_DIALOGUE", "story.choose", {{"storyId", 1}, {"stageId", 1}, {"choiceId", 1}});
    p.emit({{"scene.enter", 2}, {"combat.win", 1}});
    require(p.record().at("stageId") == 1);
    p.emit({{"scene.enter", 1}, {"scene.interact", 11}});
    require(p.record().at("stageId") == 2);
    p.now = 127;
    p.run("story.start", first);
    require(p.record().at("startedAt") == 123 && p.record().at("stageId") == 2);
    p.emit({{"scene.interact", 11}, {"scene.flag", 101}});
    p.denied("UNKNOWN_STORY_CHOICE", "story.choose", {{"storyId", 1}, {"stageId", 3}, {"choiceId", 3}});
    p.denied("MISSING_FIELD", "story.choose", {{"storyId", 1}, {"choiceId", 1}});
    auto other = p;
    p.run("story.choose", ferry);
    p.denied("STALE_STORY_STAGE", "story.choose", fishing);
    p.denied("PREREQUISITE_NOT_MET", "story.start", second);
    require(p.record().at("stageId") == 4 && p.record().at("choices").at("3") == 1);
    p.emit({{"combat.win", 1}, {"dungeon.clear", 1}});
    require(p.record().at("stageId") == 6 && !p.record().contains("script"));
    require(p.record().at("completedAt") == 127 && p.state.at("inventory").empty());
    p.run("story.start", second);
    p.denied("REWARD_NOT_READY", "story.claim", second);
    p.emit({{"dungeon.clear", 1}});
    p.run("story.claim", second);
    p.run("story.claim", first);
    p.run("story.start", first);
    p.denied("REWARD_ALREADY_CLAIMED", "story.claim", first);
    require(p.state.at("inventory") == Json{{"101", 1}, {"103", 1}});

    // An active script, including its choices and rewards, survives retirement.
    other.rules.erase("stories");
    other.state = Json::parse(other.state.dump());
    other.run("story.choose", fishing);
    require(other.record().at("stageId") == 5);
    other.emit({{"combat.win", 1}});
    require(other.record().at("stageId") == 7 && other.record().at("ending") != p.record().at("ending"));
    other.rules["economy"]["slots"] = 1;
    other.state["inventory"]["44"] = 1;
    other.denied("INVENTORY_FULL", "story.claim", first);
    other.state["inventory"].clear();
    other.run("story.claim", first);
    require(other.state.at("inventory") == Json{{"102", 1}});
    require(other.record().contains("claimedAt") && !other.record().contains("pendingRewards"));
}

void history() {
    Player p;
    p.state["scene"] = {{"sceneId", 1}, {"entities", {{"11", {{"usedAt", 77}}}}}};
    p.run("story.start", first);
    require(p.record().at("stageId") == 3);
    p.run("story.choose", ferry);
    require(p.record().at("stageId") == 4);

    Player q;
    auto& stage = q.rules["stories"]["1"]["stages"]["2"];
    stage["signal"] = "scene.flag";
    stage["id"] = 101;
    stories::validate(q.rules);
    q.run("story.start", first);
    q.state["scene"]["flags"]["101"] = true;
    q.emit({{"scene.enter", 1}, {"scene.flag", 101}});
    require(q.record().at("stageId") == 2);
    q.run("story.start", first);
    require(q.record().at("stageId") == 3);
}

void dialogue_chain() {
    Player p;
    auto& stage = p.rules["stories"]["1"]["stages"];
    stage["4"] = stage.at("3");
    stage["4"]["choices"]["1"]["next"] = 6;
    stage["4"]["choices"]["2"]["next"] = 7;
    stage["6"].erase("rewards");
    stories::validate(p.rules);
    p.run("story.start", first);
    p.emit({{"scene.enter", 1}});
    p.emit({{"scene.interact", 11}});
    p.run("story.choose", ferry);
    p.denied("STALE_STORY_STAGE", "story.choose", ferry);
    p.run("story.choose", {{"storyId", 1}, {"stageId", 4}, {"choiceId", 1}});
    require(p.record().at("choices") == Json{{"3", 1}, {"4", 1}});
    p.run("story.claim", first);
    require(p.state.at("inventory").empty());
    p.denied("REWARD_ALREADY_CLAIMED", "story.claim", first);
}

void delivery() {
    Player p;
    const Json third{{"storyId", 3}};
    const Json offer{{"storyId", 3}, {"stageId", 1}, {"items", {{"101", 2}, {"102", 1}}}};
    p.denied("STORY_NOT_STARTED", "story.deliver", offer);
    p.denied("PREREQUISITE_NOT_MET", "story.start", third);
    p.run("story.start", first);
    p.denied("NOT_STORY_DELIVERY", "story.deliver", {{"storyId", 1}, {"stageId", 1}, {"items", {{"101", 2}}}});
    p.emit({{"scene.enter", 1}});
    p.emit({{"scene.interact", 11}});
    p.run("story.choose", ferry);
    p.emit({{"combat.win", 1}});
    p.run("story.start", third);
    p.denied("REWARD_NOT_READY", "story.claim", third);
    p.denied("MISSING_FIELD", "story.deliver", {{"storyId", 3}, {"stageId", 1}});
    p.denied("STALE_STORY_STAGE", "story.deliver", {{"storyId", 3}, {"stageId", 2}, {"items", offer.at("items")}});
    p.denied("STORY_REGION_REQUIRED", "story.deliver", offer);
    p.state["scene"] = {{"sceneId", 1}, {"position", {4, 0, 0}}, {"regions", {{"71", {{"inside", true}}}}}};
    p.denied("STORY_REGION_REQUIRED", "story.deliver", offer);
    p.state["scene"]["position"] = {7, 0, 0};
    p.state["inventory"] = {{"101", 2}};
    p.denied("INSUFFICIENT_ITEMS", "story.deliver", offer);
    p.state["inventory"]["102"] = 2;
    auto bad = offer;
    bad["items"]["101"] = 2.0;
    p.denied("INVALID_NUMBER", "story.deliver", bad);
    bad["items"]["101"] = 1;
    p.denied("STORY_COST_MISMATCH", "story.deliver", bad);
    p.rules["stories"]["3"]["stages"]["1"]["cost"]["101"] = 1;
    p.state = Json::parse(p.state.dump());
    p.denied("STORY_COST_MISMATCH", "story.deliver", bad);
    p.run("story.deliver", offer);
    require(p.state.at("inventory") == Json{{"102", 1}});
    p.denied("STALE_STORY_STAGE", "story.deliver", offer);
    p.run("story.claim", third);
    require(p.state.at("inventory") == Json{{"102", 1}, {"109", 2}});
    p.denied("REWARD_ALREADY_CLAIMED", "story.claim", third);

    // A delivery without a location can be settled from its saved script anywhere.
    Player q;
    auto& script = q.rules["stories"]["3"];
    script.erase("requires");
    script["stages"]["1"].erase("regionId");
    stories::validate(q.rules);
    q.state["inventory"] = offer.at("items");
    q.run("story.start", third);
    q.rules.erase("stories");
    q.run("story.deliver", offer);
    require(q.state.at("inventory").empty() && q.state.at("stories").at("3").contains("completedAt"));
}

void counters() {
    Player p;
    auto& stages = p.rules["stories"]["1"]["stages"];
    p.rules["economy"]["shop"]["1"] = Json::object();
    for (auto key : {"1", "2"}) {
        auto& stage = stages.at(key);
        stage["signal"] = "shop.buy";
        stage["id"] = 1;
        stage["target"] = INT32_MAX;
        stage.erase("retroactive");
    }
    stories::validate(p.rules);
    p.run("story.start", first);
    p.emit({{"shop.buy", 1, 4}, {"shop.buy", 2, 8}});
    require(p.record().at("progress") == 4);
    p.emit({{"shop.buy", 1, INT32_MAX}, {"shop.buy", 1, 6}});
    require(p.record().at("stageId") == 2 && p.record().at("progress") == 0);
    p.emit({{"shop.buy", 1, INT32_MAX}});
    require(p.record().at("stageId") == 3);
}
} // namespace

int main() {
    try {
        validation();
        branching();
        history();
        dialogue_chain();
        delivery();
        counters();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
