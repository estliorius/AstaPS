#include "../src/protocol/areas.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

const Json empty = Json::object();

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Area packet assertion at line " + std::to_string(at.line()));
}

Json rules() {
    Json merged = empty;
    for (const auto* name : {"scenes.json", "world.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        merged.update(Json::parse(file));
    }
    // Use the same effect list immediately so the wire tests need no wall-clock sleeps.
    auto& scene = merged["scenes"]["1"];
    scene["entities"]["11"]["onInteract"] = scene.at("timers").at("501").at("steps");
    merged["world"]["scenes"]["1"]["points"]["2"]["position"] = Json::array({4, 0, 0});
    return merged;
}

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules()};
    protocol::Dispatcher dispatcher{registry, players};
    const std::int32_t uid = db.create_account("explorer", "test password", 42).uid;
    std::set<string_view> tested;

    protocol::Frame frame(string_view name, const Json& input) const {
        return {registry.id(name).value(), {}, registry.encode(name, input)};
    }

    void denied(string_view name, const Json& input, string_view code,
                std::source_location at = std::source_location::current()) const {
        const auto before = players.get(uid);
        try {
            dispatcher.dispatch(uid, frame(name, input), code == "REVISION_REQUIRED"
                ? std::nullopt : std::optional(before.version));
        } catch (const domain::Error& error) {
            if (error.what() != code)
                throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
            const auto after = players.get(uid);
            require(before.version == after.version && before.state == after.state, at);
            return;
        }
        throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
    }

    Json send(string_view name, const Json& input, bool write = false) {
        const auto version = players.get(uid).version;
        if (write) denied(name, input, "REVISION_REQUIRED");
        auto reply = dispatcher.dispatch(uid, frame(name, input), write ? std::optional(version) : std::nullopt);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        auto response = std::string(name.substr(0, name.size() - 3)) + "Rsp";
        if (name == "GetRegionSearchReq") response = "RegionSearchNotify";
        if (name == "EnterTransPointRegionNotify") response = "ScenePointUnlockNotify";
        require(registry.name(reply.frame.opcode) == response);
        tested.insert(name);
        return registry.decode(response, reply.frame.body);
    }
};
} // namespace

int main() {
    Fixture f;
    const Json first{{"scene_id", 1}};
    const Json both{{"area_id_list", {2, 1}}};
    const Json point{{"scene_id", 1}, {"point_id", 1}};
    const Json npc{{"scene_id", 2}, {"npc_id_list", {21}}};
    const Json wheel{{"gadget_entity_id", 11}, {"gadget_id", 11}, {"interact_count", 1}};
    const Json chest{{"gadget_entity_id", 12}};
    auto motion = [&](double x) -> Json {
        return {{"entity_id", f.uid}, {"motion_info", {{"pos", {{"x", x}}}}},
                {"scene_time", 123}, {"reliable_seq", 456}};
    };

    f.denied("GetSceneAreaReq", {{"scene_id", 1}, {"belong_uid", f.uid + 1}}, "UID_MISMATCH");
    f.denied("GetSceneAreaReq", {{"scene_id", 3}}, "UNKNOWN_SCENE");
    f.denied("GetAreaExplorePointReq", {{"area_id_list", {1, 1}}}, "DUPLICATE_ID");
    f.denied("_GetMultiAreaExplorePercentReq", empty, "INVALID_BATCH");
    f.denied("GetSceneNpcPositionReq", npc, "SCENE_NOT_VISITED");
    f.denied("UnlockTransPointReq", point, "NO_ACTIVE_SCENE");
    f.denied("EnterWorldAreaReq", {{"area_id", 2}}, "GATE_REQUIRED");
    f.denied("EnterWorldAreaReq", {{"area_id", 1}, {"area_type", 3}}, "UNKNOWN_AREA_TYPE");
    f.denied("GadgetInteractReq", wheel, "NO_ACTIVE_SCENE");
    require(f.send("GetSceneAreaReq", first) == first);
    require(f.send("GetAreaExplorePointReq", both).at("explore_point_list") == Json::array({0, 0}));

    const Json enter{{"area_id", 1}, {"area_type", 1}};
    require(f.send("EnterWorldAreaReq", enter, true) == enter);
    require(f.send("GetSceneAreaReq", first).at("area_id_list") == Json::array({1}));
    require(f.send("UnlockTransPointReq", point, true).empty());
    require(f.players.get(f.uid).state.at("inventory").at("101") == 2);
    f.denied("UnlockTransPointReq", {{"scene_id", 1}, {"point_id", 2}}, "WAYPOINT_TOO_FAR");
    f.denied("NpcTalkReq", {{"npc_entity_id", 11}}, "INVALID_ENTITY_KIND");
    f.denied("GadgetInteractReq", {{"gadget_entity_id", 11}, {"gadget_id", 12}}, "INVALID_INTERACTION");
    f.denied("GadgetInteractReq", {{"gadget_entity_id", 11}, {"interact_count", 2}}, "INVALID_INTERACTION");
    f.denied("GadgetInteractReq", {{"gadget_entity_id", 11}, {"op_type", "InterOpType_INTER_OP_START"}}, "INVALID_FIELDS");
    f.denied("GadgetInteractReq", chest, "ENTITY_TOO_FAR");
    require(f.send("GadgetInteractReq", wheel, true).at("interact_type") == "InteractType_INTERACT_QUEST_GADGET");
    f.denied("GadgetInteractReq", wheel, "ENTITY_ALREADY_USED");
    f.denied("SceneEntityMoveReq", {{"entity_id", f.uid + 1}}, "UID_MISMATCH");
    f.denied("SceneEntityMoveReq", motion(0.5), "INVALID_POSITION");
    f.denied("SceneEntityMoveReq", motion(5), "SCENE_STEP_TOO_LARGE");
    auto invalid = motion(1);
    invalid["motion_info"]["speed"] = {{"x", 3}};
    f.denied("SceneEntityMoveReq", invalid, "INVALID_FIELDS");
    const auto move = f.send("SceneEntityMoveReq", motion(4), true);
    require(move.at("reliable_seq") == 456 && move.at("scene_time") == 123);
    const Json quest{{"quest_id", 1}, {"point_id", 2}};
    const Json region{{"scene_id", 1}, {"point_id", 2}};
    f.denied("QuestTransmitReq", {{"quest_id", 2}, {"point_id", 2}}, "QUEST_POINT_MISMATCH");
    f.denied("QuestTransmitReq", quest, "PREREQUISITE_NOT_MET");
    f.denied("EnterTransPointRegionNotify", region, "PREREQUISITE_NOT_MET");
    f.players.execute(f.uid, "quest.accept", {{"questId", 1}});
    f.players.administer(f.uid, "quest.progress", {{"questId", 1}, {"progress", 2}});
    f.denied("QuestTransmitReq", quest, "WAYPOINT_LOCKED");
    require(f.send("EnterTransPointRegionNotify", region, true).at("point_list") == Json::array({2}));
    require(f.send("QuestTransmitReq", quest, true) == quest);
    require(f.send("GadgetInteractReq", chest, true).at("interact_type") == "InteractType_INTERACT_OPEN_CHEST");
    require(f.players.get(f.uid).state.at("inventory").at("42") == 3);
    require(f.send("GetAreaExplorePointReq", both).at("explore_point_list") == Json::array({0, 3}));
    require(f.send("_GetMultiAreaExplorePercentReq", both).at("_area_explore_percent") == 42);
    f.send("SceneEntityMoveReq", motion(7), true);
    auto progress = [&] {
        auto result = f.send("GetRegionSearchReq", empty);
        require(result.at("uid") == f.uid);
        return result.at("region_search_list").at(0).at("region_search_list").at(0);
    };
    require(progress().at("state") == "RegionSearchState_REGION_SEARCH_STARTED");
    f.send("SceneEntityMoveReq", motion(4), true);
    require(!progress().contains("is_entered"));
    f.send("SceneEntityMoveReq", motion(7), true);
    require(progress().at("state") == "RegionSearchState_REGION_SEARCH_FINISHED");
    require(progress().at("progress") == 2);
    Json group{{"group_id", 1}, {"source_entity_id", f.uid}, {"target_entity_id", 13},
               {"event_type", 1}, {"token", 9}};
    auto fake = group;
    fake["source_name"] = "run-script";
    f.denied("_ExecuteGroupInterActionReq", fake, "INVALID_FIELDS");
    group["source_entity_id"] = f.uid + 1;
    f.denied("_ExecuteGroupInterActionReq", group, "UID_MISMATCH");
    group["source_entity_id"] = f.uid;
    require(f.send("_ExecuteGroupInterActionReq", group, true).at("token") == 9);
    f.denied("_ExecuteGroupInterActionReq", group, "NO_ACTIVE_SCENE");
    const Json option{{"gadget_entity_id", 22}, {"option_id", 2}};
    f.denied("GadgetInteractReq", {{"gadget_entity_id", 22}}, "SCENE_OPTION_REQUIRED");
    f.denied("SelectWorktopOptionReq", {{"gadget_entity_id", 22}, {"option_id", 3}}, "UNKNOWN_SCENE_OPTION");
    require(f.send("SelectWorktopOptionReq", option, true) == option);
    require(f.players.get(f.uid).state.at("scene").at("flags").at("107") == true);
    const auto areas = f.send("GetMapAreaReq", empty).at("map_area_info_list");
    require(areas.size() == 2 && areas[0].at("is_open") && areas[1].at("is_open"));
    require(f.send("GetSceneNpcPositionReq", npc).at("npc_info_list").at(0).at("pos").at("y") == 4);
    f.denied("GadgetInteractReq", {{"gadget_entity_id", 21}}, "INVALID_ENTITY_KIND");
    f.denied("NpcTalkReq", {{"npc_entity_id", 21}, {"talk_id", 22}}, "INVALID_INTERACTION");
    f.denied("NpcTalkReq", {{"npc_entity_id", 21}, {"entity_id", f.uid + 1}}, "UID_MISMATCH");
    require(f.send("NpcTalkReq", {{"npc_entity_id", 21}}, true).at("cur_talk_id") == 21);
    require(f.send("_GetMultiAreaExplorePercentReq", both).at("_area_explore_percent") == 100);
    require(f.tested.size() == protocol::handlers::area_requests.size());
    for (auto req : protocol::handlers::area_requests) require(f.tested.contains(req));
}
