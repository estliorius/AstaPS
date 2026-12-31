#include "packet_fixture.hpp"
#include "../src/protocol/journal.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"onboarding.json", "combat.json", "trials.json", "scenes.json", "journal.json"});
    const auto stories = examples({"stories.json"});
    rules["stories"]["1"] = stories.at("stories").at("1");
    PacketFixture<> f(rules);
    constexpr auto marks = "GetMapMarkTipsReq", read = "SetCodexPushtipsReadReq",
                   reward = "GetPushTipsRewardReq", option = "SetOpenStateReq";
    const Json first{{"type_id", 1}, {"codex_id", 401}}, second{{"type_id", 2}, {"codex_id", 402}},
               last{{"type_id", 3}, {"codex_id", 403}}, batch{{"push_tips_id_list", Json::array({1, 2})}};
    const auto uid = f.uid;
    auto act = [&](string_view action, const Json& args) { f.players.execute(uid, action, args); };
    f.denied(read, first, "EMPTY_ROSTER");
    f.denied(marks, empty, "EMPTY_ROSTER");
    act("onboarding.start", {{"avatarId", 7}});
    f.denied(read, first, "TUTORIAL_UNREAD");
    f.denied(reward, batch, "TUTORIAL_UNREAD");
    act("onboarding.tutorial", {{"tutorialId", 1}});
    act("onboarding.tutorial", {{"tutorialId", 2}});
    act("story.start", {{"storyId", 1}});
    act("scene.enter", {{"sceneId", 1}});
    f.denied(read, first, "CODEX_LOCKED");
    f.denied(read, {{"type_id", 2}, {"codex_id", 401}}, "CODEX_TYPE_MISMATCH");
    act("scene.interact", {{"entityId", 11}});
    require(f.send(marks, empty, false).empty());
    require(f.send(read, first) == first);
    f.denied(read, second, "CODEX_LOCKED");
    f.denied(reward, batch, "CODEX_READ_REQUIRED");
    f.denied(reward, {{"push_tips_id_list", Json::array({1, 1})}}, "DUPLICATE_ID");
    f.denied(reward, empty, "INVALID_BATCH");
    const auto clue = f.send(marks, empty, false);
    require(clue.at("mark_tips_list").size() == 1);
    require(clue.at("mark_tips_list").front().at("point_id_list") == Json::array({1}));
    f.denied(option, {{"key", 1}, {"value", 1}}, "UNKNOWN_JOURNAL_OPTION");
    f.denied(option, {{"key", 9001}, {"value", 2}}, "OUT_OF_RANGE");
    const auto profile = f.players.get(uid).state.at("profile");
    const auto disabled = f.send(option, {{"key", 9001}, {"value", 0}});
    require(disabled.at("key") == 9001 && disabled.value("value", 0) == 0);
    require(f.send(marks, empty, false).empty());
    const Json enable{{"key", 9001}, {"value", 1}};
    require(f.send(option, enable) == enable);
    require(f.send(marks, empty, false) == clue && f.players.get(uid).state.at("profile") == profile);
    act("trials.enter", {{"trialId", 301}});
    require(f.send(marks, empty, false).empty());
    for (auto skill : {"guard", "basic", "basic"}) act("trials.turn", {{"skill", skill}});
    require(f.send(marks, empty, false).empty());
    require(f.send(read, second) == second);
    f.denied(read, last, "CODEX_LOCKED");
    act("story.choose", {{"storyId", 1}, {"stageId", 3}, {"choiceId", 1}});
    act("combat.start", {{"encounterId", 1}});
    act("combat.turn", {{"skill", "basic"}});
    act("combat.turn", {{"skill", "basic"}});
    require(f.send(read, last) == last);
    const auto before = f.players.get(uid);
    domain::Players::Transaction concurrent(f.players, uid, before.version);
    concurrent.apply("journal.claim", {{"tutorialIds", Json::array({1, 2})}});
    require(f.send(reward, batch) == batch);
    try {
        concurrent.commit();
        require(false);
    } catch (const storage::Conflict&) {}
    const auto after = f.players.get(uid);
    require(after.state.at("journal").at("claims").size() == 2);
    require(after.state.at("inventory").at("101") == before.state.at("inventory").at("101").get<int>() + 2);
    require(after.state.at("inventory").at("109") == 1);
    f.denied(reward, batch, "REWARD_ALREADY_CLAIMED");
    f.uid = f.db.create_account("other", "another test password", 43).uid;
    f.denied(reward, batch, "EMPTY_ROSTER");
    require(f.tested.size() == protocol::handlers::journal_requests.size());
    for (auto request : protocol::handlers::journal_requests) require(f.tested.contains(request));
}
