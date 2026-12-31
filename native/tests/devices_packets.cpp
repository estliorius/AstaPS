#include "packet_fixture.hpp"
#include "../src/protocol/devices.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"scenes.json", "devices.json"}));
    const auto uid = f.uid;
    f.players.administer(uid, "avatar.grant", {{"avatarId", 7}});
    f.players.administer(uid, "inventory.give", {{"items", {{"101", 3}}}});
    f.players.execute(uid, "scene.enter", {{"sceneId", 1}});
    constexpr auto create = "EvtCreateGadgetNotify";
    constexpr auto destroy = "EvtDestroyGadgetNotify";
    constexpr auto update = "UpdateAbilityCreatedMovingPlatformNotify";
    constexpr auto modify = "ObstacleModifyNotify";

    const Json barrier{{"owner_entity_id", uid}, {"config_id", 602}};
    const Json lamp{{"owner_entity_id", uid}, {"config_id", 601}};
    f.denied(create, barrier, "DEVICE_FLAG_REQUIRED");
    f.players.execute(uid, "scene.interact", {{"entityId", 11}});
    auto bad = barrier;
    bad["owner_entity_id"] = uid + 1;
    f.denied(create, bad, "UID_MISMATCH");
    bad = barrier;
    bad["entity_id"] = 11;
    f.denied(create, bad, "INVALID_FIELDS");
    bad = barrier;
    bad["init_pos"] = {{"x", 1}};
    f.denied(create, bad, "INVALID_POSITION");
    const auto wall = f.send(create, barrier);
    require(wall.at("init_pos").at("x") == -4 && wall.at("owner_entity_id") == uid);
    const auto handle = wall.at("entity_id");
    const Json box{{"obstacle_id", handle}, {"center", {{"x", -4}}}, {"extents", {{"x", 1}, {"y", 1}, {"z", 1}}},
                   {"shape", "ShapeType_OBSTACLE_SHAPE_BOX"}};
    const Json activate{{"scene_id", 1}, {"add_obstacles", Json::array({box})}};
    bad = activate;
    bad["add_obstacles"][0]["center"]["x"] = 0;
    f.denied(modify, bad, "INVALID_DEVICE_BOX");
    bad = activate;
    bad["add_obstacles"][0]["extents"]["y"] = 3;
    f.denied(modify, bad, "INVALID_DEVICE_BOX");
    bad = activate;
    bad["remove_obstacle_ids"] = Json::array({handle});
    f.denied(modify, bad, "DUPLICATE_ID");
    require(f.send(modify, activate) == activate);
    f.denied(modify, activate, "DEVICE_UNCHANGED");
    f.denied("QueryPathReq", {{"scene_id", 1}, {"destination_pos", Json::array({box.at("center")})}}, "SCENE_OBSTRUCTED");
    const auto before = f.players.get(uid);
    try {
        f.players.execute(uid, "scene.move", {{"position", {-4, 0, 0}}}, before.version);
        require(false);
    } catch (const domain::Error& error) {
        require(string_view(error.what()) == "SCENE_OBSTRUCTED");
        require(f.players.get(uid).state == before.state);
    }
    const Json remove{{"entity_id", handle}};
    f.uid = f.db.create_account("observer", "a different password", 43).uid;
    f.denied(destroy, remove, "DEVICE_NOT_FOUND");
    f.uid = uid;
    require(f.send(destroy, remove) == remove);
    f.denied(destroy, remove, "DEVICE_NOT_FOUND");
    const auto light = f.send(create, lamp);
    const auto platform = f.send(create, {{"owner_entity_id", uid}, {"config_id", 603}});
    const Json move{{"entity_id", platform.at("entity_id")}, {"op_type", "OpType_OP_ACTIVATE"}};
    f.denied(update, {{"entity_id", light.at("entity_id")}, {"op_type", "OpType_OP_ACTIVATE"}}, "INVALID_DEVICE_KIND");
    f.denied(update, move, "DEVICE_POSITION_REQUIRED");
    f.players.execute(uid, "scene.move", {{"position", {0, 0, 3}}});
    require(f.send(update, move) == move);
    const auto state = f.players.get(uid).state;
    require(state.at("scene").at("position") == Json::array({-6, 0, 3}));
    require(state.at("devices").at("activated").size() == 3 && state.at("inventory").empty());
    require(f.tested.size() == protocol::handlers::devices_requests.size());
    for (auto name : protocol::handlers::devices_requests) require(f.tested.contains(name));
}
