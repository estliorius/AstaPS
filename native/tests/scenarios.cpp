#include "example_rules.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/scenes.hpp>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
const Json map{{"sceneId", 1}};
const Json story{{"storyId", 4}};
const Json keeper{{"storyId", 4}, {"stageId", 1}, {"entityId", 31}};
const Json station{{"storyId", 4}, {"stageId", 2}, {"entityId", 32}};
const Json finish{{"storyId", 4}, {"stageId", 3}};

Json rules() { return examples({"scenes.json", "scenarios.json"}); }

template<class F>
void rejects(string_view error, F&& action, std::source_location at = std::source_location::current()) {
    try {
        action();
    } catch (const domain::Error& e) {
        if (e.what() == error) return;
        throw std::runtime_error("Wrong rejection at " + std::to_string(at.line()) + ": " + e.what());
    }
    throw std::runtime_error("Expected rejection at " + std::to_string(at.line()));
}

void definitions() {
    auto invalid = [](string_view expected, auto change) {
        auto doc = rules();
        change(doc);
        rejects(expected, [&] { domain::Rules check(doc); });
    };
    invalid("UNKNOWN_SCENE", [](Json& doc) { doc["scenarios"]["4"]["sceneId"] = 33; });
    invalid("DUPLICATE_STORY", [](Json& doc) { doc["stories"]["4"] = empty; });
    invalid("DUPLICATE_SCENE_ENTITY", [](Json& doc) {
        auto& actors = doc["scenarios"]["4"]["actors"];
        actors["11"] = actors["31"];
    });
    invalid("ACTOR_MISMATCH", [](Json& doc) { doc["scenarios"]["4"]["actors"]["31"]["stageId"] = 2; });
    invalid("INVALID_INTERLUDE", [](Json& doc) {
        doc["scenarios"]["4"]["story"]["stages"]["3"]["lines"] = Json::array();
    });
    invalid("DUPLICATE_INTERLUDE", [](Json& doc) {
        doc["stories"]["5"] = doc["scenarios"]["4"]["story"];
    });
    invalid("OUT_OF_RANGE", [](Json& doc) {
        doc["scenarios"]["4"]["story"]["stages"]["3"]["minSeconds"] = 301;
    });
}

void sources() {
    auto doc = examples({"scenes.json", "world.json"});
    auto& zone = doc["scenes"]["1"]["zones"][0];
    zone["onLeave"].push_back({{"op", "flag"}, {"flagId", 901}});
    doc["scenes"]["1"]["entities"]["11"]["onInteract"].push_back(Json::parse(R"({
        "op":"quest","condition":{"questId":1,"status":"active"},
        "then":[{"op":"flag","flagId":902}],"else":[{"op":"flag","flagId":903}]})"));
    const domain::SignalSources signals(doc);
    for (int id : {105, 106, 107, 901, 902, 903}) {
        require(signals.contains("scene.flag", id));
        require(signals.once("scene.flag", id));
        doc["stories"][std::to_string(id)] = {{"title", "Trigger"}, {"start", 1},
            {"stages", {{"1", {{"type", "objective"}, {"text", "Test"}, {"signal", "scene.flag"},
                               {"id", id}, {"target", 1}, {"next", 2}}},
                        {"2", {{"type", "ending"}, {"text", "Done"}}}}}};
    }
    require(!signals.contains("scene.flag", 904));
    domain::Rules check(doc);
}

void play() {
    auto data = rules();
    data["scenarios"]["4"]["story"]["stages"]["3"]["minSeconds"] = 4;
    domain::Rules campaign(data);
    auto catalog = campaign.catalog();
    const auto& role = catalog.at("scenes").at("1").at("entities").at("31");
    require(role.contains("storyRole") && !role.contains("onInteract"));
    require(!catalog.contains("scenarios") && catalog.at("stories").contains("4"));

    Json state{{"schema", 1}, {"profile", {{"level", 1}}}, {"inventory", empty}};
    std::int64_t now = 600;
    auto act = [&](string_view name, const Json& args) {
        Json next = state;
        campaign.apply(next, name, args, now, false);
        state.swap(next);
    };
    act("scene.enter", map);
    rejects("ACTOR_STAGE_REQUIRED", [&] { act("scene.spawn", keeper); });
    act("story.start", story);
    rejects("NOT_AN_INTERLUDE", [&] { act("story.continue", {{"storyId", 4}, {"stageId", 1}}); });
    rejects("ACTOR_NOT_SPAWNED", [&] { act("scene.interact", {{"entityId", 31}}); });
    rejects("ACTOR_STAGE_REQUIRED", [&] { act("scene.spawn", station); });
    act("scene.move", {{"position", {4, 0, 0}}});
    rejects("ENTITY_TOO_FAR", [&] { act("scene.spawn", keeper); });
    act("scene.move", {{"position", {0, 0, 0}}});
    act("scene.spawn", keeper);
    rejects("ACTOR_ALREADY_SPAWNED", [&] { act("scene.spawn", keeper); });
    act("scene.despawn", keeper);
    rejects("ACTOR_NOT_SPAWNED", [&] { act("scene.despawn", keeper); });
    act("scene.spawn", keeper);
    act("scene.interact", {{"entityId", 31}});
    require(!state.at("scene").at("entities").at("31").contains("spawnedAt"));
    rejects("ACTOR_STAGE_REQUIRED", [&] { act("scene.spawn", keeper); });
    now += 2;
    act("scene.spawn", station);
    act("scene.interact", {{"entityId", 32}});
    require(state.at("stories").at("4").at("stageStartedAt") == now);
    require(state.at("scene").at("flags").at("4102") == true);
    now -= 1;
    rejects("CLOCK_ROLLBACK", [&] { act("story.continue", finish); });
    now += 4;
    rejects("INTERLUDE_NOT_READY", [&] { act("story.continue", finish); });
    ++now;
    // The running interlude keeps its original script and payout on reload.
    domain::Rules changed(rules());
    changed.apply(state, "story.continue", finish, now, false);
    rejects("STALE_STORY_STAGE", [&] { act("story.continue", finish); });
    act("story.claim", story);
    require(state.at("inventory") == Json{{"103", 2}});
    rejects("REWARD_ALREADY_CLAIMED", [&] { act("story.claim", story); });
}
} // namespace

int main() {
    definitions();
    sources();
    play();
}
