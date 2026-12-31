#include "packet_fixture.hpp"
#include "../src/protocol/objectives.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"workshop.json"}));
    constexpr auto single = "AddQuestContentProgressReq", multi = "_AddQuestContentProgressBatchReq";
    constexpr auto cancel = "CancelCoopTaskReq", simple = "WatcherEventNotify";
    constexpr auto staged = "WatcherEventStageNotify", typed = "WatcherEventTypeNotify";
    const Json first{{"content_type", 1}, {"param", 301}, {"add_progress", 1}};
    const Json second{{"content_type", 2}, {"param", 302}, {"add_progress", 1}};
    const Json chapter{{"chapter_id", 3}}, quest{{"questId", 3}}, buy{{"id", 12}, {"count", 2}};
    auto play = [&](string_view name, const Json& input) { f.players.execute(f.uid, name, input); };
    auto where = [&]() { return f.players.get(f.uid).state.at("objectives").at("3"); };
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    play("daily.claim", empty);
    f.denied(single, first, "OBJECTIVE_NOT_ACTIVE");
    play("quest.accept", quest);
    f.denied(single, first, "OBJECTIVE_CREDIT_REQUIRED");
    play("shop.buy", buy);
    f.denied(multi, {{"progress_info_list", {first, first}}}, "DUPLICATE_WATCHER");
    f.denied(multi, {{"progress_info_list", {first, second}}}, "OBJECTIVE_CREDIT_REQUIRED");
    require(where().at("progress").at("301").at("pending") == 2);
    require(f.send(single, first).at("content_type") == 1);
    require(f.send(cancel, chapter) == chapter);
    f.denied(cancel, chapter, "OBJECTIVE_NOT_ACTIVE");
    require(f.players.get(f.uid).state.at("inventory").at("101") == 4);
    play("quest.accept", quest);
    f.denied(single, first, "OBJECTIVE_CREDIT_REQUIRED");
    play("shop.buy", buy);
    play("craft", {{"id", 22}, {"count", 1}});
    f.send(simple, {{"watcher_id", 301}, {"add_progress", 1}});
    require(f.send(multi, {{"progress_info_list", {first, second}}}) == empty);
    require(where().at("stage") == 2);
    f.denied(single, first, "OBJECTIVE_NOT_ACTIVE");

    play("scene.enter", {{"sceneId", 1}});
    play("field.start", {{"fieldId", 1}, {"avatarId", 7}});
    play("field.skill", {{"skill", "burst"}});
    const Json field{{"watcher_id", 303}, {"stage", 2}, {"add_progress", 1}};
    auto old = field;
    old["stage"] = 1;
    f.denied(staged, old, "OBJECTIVE_STAGE_MISMATCH");
    require(f.send(staged, field) == field);
    f.denied(staged, field, "OBJECTIVE_CREDIT_REQUIRED");
    play("combat.start", {{"encounterId", 1}, {"avatarId", 7}});
    for (int i = 0; i < 2; ++i) play("combat.turn", {{"skill", "basic"}});
    const Json report{{"watcher_trigger_type", 4}, {"param_list", {304, 2}}, {"add_progress", 1}};
    auto wrong = report;
    wrong["watcher_trigger_type"] = 3;
    f.denied(typed, wrong, "OBJECTIVE_TYPE_MISMATCH");
    wrong["param_list"] = Json::array({304});
    f.denied(typed, wrong, "INVALID_OBJECTIVE_PARAMETERS");
    require(f.send(typed, report) == report);
    f.denied(typed, report, "OBJECTIVE_NOT_ACTIVE");
    f.denied(cancel, chapter, "OBJECTIVE_NOT_ACTIVE");
    play("quest.claim", quest);
    require(f.players.get(f.uid).state.at("inventory").at("110") == 2);
    for (const auto name : protocol::handlers::objectives_requests) require(f.tested.contains(name));
}
