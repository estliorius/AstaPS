#include "example_rules.hpp"
#include <io/xiaohua/domain/players.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace {
const Json story{{"storyId", 9}}, pending{{"storyId", 9}, {"stageId", 1}}, review{{"storyId", 9}, {"stageId", 2}};
template<class F>
void reject(string_view code, F action, std::source_location at = std::source_location::current()) {
    try { action(); }
    catch (const domain::Error& error) {
        if (code != error.what()) throw;
        return;
    }
    require(false, at);
}

void journey(bool late) {
    auto data = examples({"housing.json", "scenes.json", "facilities.json", "transit.json"});
    data["stories"]["9"] = examples({"stories.json"}).at("stories").at("9");
    auto& station = data["scenes"]["1"]["onArrive"];
    station["814"] = Json::parse(R"([{"op":"flag","flagId":803}])");
    station["815"] = Json::parse(R"([{"op":"flag","flagId":804}])");
    auto changed = data;
    changed["scenes"]["2"]["onArrive"]["814"] = station.at("814");
    reject("WRONG_EVENT_SCENE", [&] { domain::Rules invalid(changed); });
    const domain::Rules rules(data);
    require(!rules.catalog().at("scenes").at("1").contains("onArrive"));
    std::int64_t now = 1700000000;
    auto state = Json::parse(R"({"schema":1,"profile":{"level":1},"inventory":{},"mail":[],
                                  "world":{"activeAvatarId":7,"avatars":{"7":{}}}})");
    auto act = [&](string_view action, const Json& args) {
        auto candidate = state;
        rules.apply(candidate, action, args, now, false);
        state.swap(candidate);
    };
    act("scene.enter", {{"sceneId", 1}});
    if (!late) {
        act("story.start", story);
        reject("STORY_HISTORY_PENDING", [&] { act("story.review", pending); });
        reject("STALE_STORY_STAGE", [&] { act("story.review", review); });
    }
    act("transit.call", {{"trackId", 81}, {"stationId", 811}});
    act("transit.ride", {{"sourceId", 811}, {"destId", 812}});
    act("transit.call", {{"trackId", 82}, {"stationId", 812}});
    now += 3;
    act("transit.ride", {{"sourceId", 812}, {"destId", 815}});
    require(state.at("scene").at("position") == Json::array({4, 0, 8}));
    require(state.at("scene").at("flags").contains("803") && state.at("scene").at("flags").contains("804"));
    if (late) {
        act("story.start", story);
    } else {
        require(state.at("stories").at("9").at("stageId") == 2);
        --now;
        reject("CLOCK_ROLLBACK", [&] { act("story.review", review); });
        ++now;
        auto forged = review;
        forged["progress"] = 1;
        reject("INVALID_FIELDS", [&] { act("story.review", forged); });
        state = Json::parse(state.dump());
        act("story.review", review);
    }
    require(state.at("stories").at("9").at("completedAt") == now);
    reject("STALE_STORY_STAGE", [&] { act("story.review", review); });
    act("story.claim", story);
    require(state.at("inventory").at("109") == 1 && state.at("inventory").at("101") == 2);
    reject("REWARD_ALREADY_CLAIMED", [&] { act("story.claim", story); });
}
} // namespace
int main() {
    journey(false);
    journey(true);
}
