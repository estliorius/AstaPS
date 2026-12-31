#include "../src/protocol/story.hpp"
#include "packet_fixture.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
using domain::Json;

void crossing(bool early) {
    PacketFixture<false> f(examples({"scenes.json", "combat.json", "dungeons.json", "devices.json", "bargains.json", "field.json", "resonance.json", "housing.json", "facilities.json", "transit.json", "fireworks.json", "sculpture.json", "beacons.json", "stories.json"}));
    const Json story{{"storyId", 6}};
    auto act = [&](string_view op, const Json& input) { f.players.execute(f.uid, op, input); };
    auto progress = [&]() { return f.players.get(f.uid).state.at("stories").at("6").at("stageId"); };
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 2}}}});
    act("scene.enter", {{"sceneId", 1}});
    if (early) act("story.start", story);
    act("devices.place", {{"deviceId", 601}});
    if (early) require(progress() == 2);
    act("devices.place", {{"deviceId", 603}});
    if (early) require(progress() == 2);
    const auto instance = f.players.get(f.uid).state.at("devices").at("lastEntityId");
    act("scene.move", {{"position", {0, 0, 3}}});
    act("devices.set", {{"entityId", instance}, {"enabled", true}});
    act("devices.remove", {{"entityId", instance}});
    if (!early) act("story.start", story);
    require(progress() == 3);
    act("story.choose", {{"storyId", 6}, {"stageId", 3}, {"choiceId", early ? 1 : 2}});
    act("story.claim", story);
    const auto state = f.players.get(f.uid).state;
    require(state.at("inventory").at(early ? "109" : "102") == (early ? 2 : 3));
    require(state.at("scene").at("position") == Json::array({-6, 0, 3}));
    f.denied("_AnecdoteFinishReq", {{"_anecdote_id", 6}}, "REWARD_ALREADY_CLAIMED");
}

int main() {
    crossing(true);
    crossing(false);
    PacketFixture<false> f(examples({"scenes.json", "combat.json", "dungeons.json", "devices.json", "bargains.json", "field.json", "resonance.json", "housing.json", "facilities.json", "transit.json", "fireworks.json", "sculpture.json", "beacons.json", "stories.json"}));
    constexpr auto lines = "PersonalLineAllDataReq", start = "UnlockPersonalLineReq";
    constexpr auto gates = "GetQuestLackingResourceReq", data = "_AnecdoteGetDataReq", claim = "_AnecdoteFinishReq";
    constexpr auto choose = "QuestUpdateQuestVarReq", deliver = "ItemGivingReq";
    const Json first{{"personal_line_id", 1}}, third{{"personal_line_id", 3}}, reward{{"_anecdote_id", 3}};
    const Json request{{"quest_id", 3}};
    const Json op{{"index", 3}, {"value", 1}};
    const Json choice{{"parent_quest_id", 1}, {"quest_id", 3}, {"parent_quest_var_seq", 1},
                      {"quest_var_op_list", Json::array({op})}};
    const Json cost{{"101", 2}, {"102", 1}};
    const Json item{{"item_id", 101}, {"count", 2}};
    const Json giving{{"giving_id", 3}, {"item_guid_count_map", cost},
                      {"item_param_list", Json::array({item, Json{{"item_id", 102}, {"count", 1}}})}};

    const auto locked = f.send(lines).at("locked_personal_line_list");
    require(locked.size() == 5 && locked.front().at("personal_line_id") == 2);
    require(locked.at(1).at("personal_line_id") == 3 && locked.at(1).at("quest_param").at("quest_id") == 1);
    require(locked.at(2).at("lock_reason") == "LockReason_QUEST" && locked.at(2).at("quest_param").at("quest_id") == 2);
    require(locked.at(3).at("personal_line_id") == 12 && locked.at(3).at("quest_param").at("quest_id") == 11);
    require(locked.back().at("personal_line_id") == 13 && locked.back().at("quest_param").at("quest_id") == 12);
    require(f.send(gates, request).at("_lacking_resource_info").at("_focused_parent_quest_id_list") == Json::array({1}));
    const auto available = f.send(data).at("_anecdote_info_list");
    require(available.front().at("state") == 1 && available.at(1).value("state", 0) == 0);
    require(available.size() == 12 && available.at(4).at("id") == 6 && available.at(4).at("state") == 1);
    require(available.at(9).at("id") == 11 && available.at(9).at("state") == 1);
    require(available.back().at("id") == 13 && available.back().value("state", 0) == 0);
    f.denied(start, empty, "MISSING_FIELD");
    f.denied(start, third, "PREREQUISITE_NOT_MET");
    f.denied(gates, {{"quest_id", 404}}, "UNKNOWN_STORY");
    f.denied(deliver, giving, "STORY_NOT_STARTED");
    require(f.send(start, first, true) == first);
    f.denied(start, first, "STORY_ALREADY_STARTED");
    f.denied(claim, {{"_anecdote_id", 1}}, "REWARD_NOT_READY");
    f.denied(choose, choice, "STALE_STORY_STAGE");
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.players.execute(f.uid, "scene.interact", {{"entityId", 11}});
    auto bad = choice;
    bad.erase("parent_quest_var_seq");
    f.denied(choose, bad, "MISSING_FIELD");
    bad = choice;
    bad["quest_var_op_list"].push_back(op);
    f.denied(choose, bad, "INVALID_STORY_OPERATION");
    bad = choice;
    bad["quest_var_op_list"][0]["is_add"] = true;
    f.denied(choose, bad, "INVALID_STORY_OPERATION");
    bad = choice;
    bad["quest_var_op_list"][0]["value"] = 4;
    f.denied(choose, bad, "UNKNOWN_STORY_CHOICE");
    require(f.send(choose, choice, true).at("parent_quest_var_seq") == 1);
    f.denied(choose, choice, "STALE_STORY_SEQUENCE");
    f.players.execute(f.uid, "combat.start", {{"encounterId", 1}, {"avatarId", 7}});
    for (int i = 0; i < 2; ++i) f.players.execute(f.uid, "combat.turn", {{"skill", "basic"}});
    const auto remaining = f.send(lines).at("locked_personal_line_list");
    require(remaining.size() == 3 && remaining.front().at("personal_line_id") == 5 &&
            remaining.at(1).at("personal_line_id") == 12 && remaining.back().at("personal_line_id") == 13);
    const auto status = [](const Json& response, int story) {
        for (const auto& row : response.at("_anecdote_info_list"))
            if (row.at("id") == story) return row.value("state", 0);
        throw std::runtime_error("Missing story");
    };
    require(f.send(start, third, true) == third);
    require(status(f.send(data), 3) == 2);
    require(f.send(gates, request).at("_lacking_resource_info").at("lacked_place_list") == Json::array({71}));
    f.denied(deliver, giving, "STORY_REGION_REQUIRED");
    f.players.execute(f.uid, "scene.move", {{"position", {4, 0, 0}}});
    f.players.execute(f.uid, "scene.move", {{"position", {7, 0, 0}}});
    require(f.send(gates, request).at("_lacking_resource_info").empty());
    require(f.players.get(f.uid).state.at("inventory") == cost);
    f.denied(deliver, {{"giving_id", 3}}, "INVALID_ITEMS");
    f.denied(deliver, {{"giving_id", 3}, {"item_param_list", Json::array({item})}}, "STORY_COST_MISMATCH");
    f.denied(deliver, {{"giving_id", 3}, {"item_param_list", Json::array({item, item})}}, "DUPLICATE_ID");
    f.denied(deliver, {{"giving_id", 3}, {"item_guid_count_map", {{"101", UINT32_MAX}}}}, "OUT_OF_RANGE");
    bad = giving;
    bad["item_guid_count_map"]["101"] = 1;
    f.denied(deliver, bad, "STORY_COST_MISMATCH");

    const auto before = f.players.get(f.uid);
    require(f.send(deliver, giving, true) == Json{{"giving_id", 3}});
    require(f.players.get(f.uid).state.at("inventory").empty());
    try {
        f.dispatcher.dispatch(f.uid, f.frame(deliver, giving), before.version);
        require(false);
    } catch (const storage::Conflict&) {}
    f.denied(deliver, giving, "STALE_STORY_STAGE");
    const auto finished = f.send(data);
    require(status(finished, 3) == 3);
    require(finished.at("_anecdote_reward_info").at("_completed_anecdote_id_list") == Json::array({1, 3}));
    require(f.send(claim, reward, true) == reward);
    require(f.players.get(f.uid).state.at("inventory") == Json{{"109", 2}});
    require(status(f.send(data), 3) == 4);
    f.denied(claim, reward, "REWARD_ALREADY_CLAIMED");
    require(f.tested.size() == protocol::handlers::story_requests.size());
    for (auto name : protocol::handlers::story_requests) require(f.tested.contains(name));
}
