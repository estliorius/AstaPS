#include "../src/protocol/scenarios.hpp"
#include "packet_fixture.hpp"

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
constexpr auto add = "QuestCreateEntityReq";
constexpr auto remove_entity = "QuestDestroyEntityReq";
constexpr auto remove_npc = "QuestDestroyNpcReq";
constexpr auto trigger = "ClientScriptEventNotify";
constexpr auto gadget = "ExecuteGadgetLuaReq";
constexpr auto finish = "CutSceneFinishNotify";

Json creation(int stage, const char* kind, int entity) {
    return {{"entity", {{"scene_id", 1}, {kind, entity}}}, {"parent_quest_id", 4}, {"quest_id", stage}};
}

void play() {
    PacketFixture<> f(examples({"scenes.json", "scenarios.json"}));
    const auto npc = creation(1, "npc_id", 31);
    const auto panel = creation(2, "gadget_id", 32);
    const Json cut{{"cutscene_id", 410}};
    const Json dismiss{{"parent_quest_id", 4}, {"npc_id", 31}};
    const Json remove{{"scene_id", 1}, {"entity_id", 32}, {"quest_id", 2}};
    const Json talk{{"source_entity_id", 42}, {"target_entity_id", 31}, {"event_type", 1}};
    const Json use{{"source_entity_id", 32}};
    f.denied(add, npc, "WRONG_SCENE");
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.denied(add, npc, "ACTOR_STAGE_REQUIRED");
    f.players.execute(f.uid, "story.start", {{"storyId", 4}});
    auto altered = npc;
    altered["entity"]["pos"] = {{"x", 2}};
    f.denied(add, altered, "INVALID_FIELDS");
    f.denied(add, creation(1, "npc_id", 11), "ACTOR_MISMATCH");
    f.denied(add, creation(2, "npc_id", 31), "ACTOR_MISMATCH");
    f.denied(add, creation(1, "gadget_id", 31), "ACTOR_MISMATCH");
    f.denied(add, panel, "ACTOR_STAGE_REQUIRED");
    f.denied(finish, cut, "NOT_AN_INTERLUDE");
    f.denied(trigger, talk, "ACTOR_NOT_SPAWNED");
    auto result = f.send(add, npc);
    require(result.at("entity_id") == 31 && result.at("entity").at("pos").at("z") == 1);
    f.denied(add, npc, "ACTOR_ALREADY_SPAWNED");
    f.denied(remove_npc, {{"npc_id", 31}, {"parent_quest_id", 5}}, "ACTOR_MISMATCH");
    require(f.send(remove_npc, dismiss) == dismiss);
    f.denied(remove_npc, dismiss, "ACTOR_NOT_SPAWNED");
    f.send(add, npc);
    altered = talk;
    altered["source_entity_id"] = 41;
    f.denied(trigger, altered, "UID_MISMATCH");
    altered = talk;
    altered["event_type"] = 99;
    f.denied(trigger, altered, "INVALID_SCENE_EVENT");
    f.denied(gadget, {{"source_entity_id", 31}}, "INVALID_ENTITY_KIND");
    require(f.send(trigger, talk) == talk);
    f.denied(add, npc, "ACTOR_STAGE_REQUIRED");
    require(f.send(add, panel).at("entity_id") == 32);
    require(f.send(remove_entity, remove) == remove);
    f.denied(gadget, use, "ACTOR_NOT_SPAWNED");
    f.send(add, panel);
    f.denied(gadget, {{"source_entity_id", 32}, {"param2", 2}}, "INVALID_FIELDS");
    require(f.send(gadget, use) == empty);
    f.denied(finish, {{"cutscene_id", 500}}, "NOT_AN_INTERLUDE");
    require(f.send(finish, cut) == cut);
    f.denied(finish, cut, "NOT_AN_INTERLUDE");
    require(f.players.get(f.uid).state.at("stories").at("4").contains("completedAt"));
    require(f.tested.size() == protocol::handlers::scenario_requests.size());
    for (auto name : protocol::handlers::scenario_requests) require(f.tested.contains(name));
}
} // namespace

int main() { play(); }
