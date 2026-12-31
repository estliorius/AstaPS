#include "packet_fixture.hpp"
#include "../src/protocol/hazards.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    const auto rules = examples({"scenes.json", "world.json", "hazards.json"});
    PacketFixture<> f(rules);
    const domain::Rules engine(rules);
    constexpr auto drown = "SceneEntityDrownReq";
    constexpr auto animation = "AvatarDieAnimationEndReq";
    constexpr auto revive = "WorldPlayerReviveReq";
    constexpr auto trigger = "ExecuteGroupTriggerReq";
    constexpr auto jump = "PersonalSceneJumpReq";
    constexpr auto leave = "ExitTransPointRegionNotify";

    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.denied(drown, {{"entity_id", f.uid + 1}}, "UID_MISMATCH");
    f.denied(drown, {{"entity_id", f.uid}}, "NOT_IN_WATER");
    f.denied(revive, empty, "AVATAR_NOT_DOWN");
    const Json point{{"scene_id", 1}, {"point_id", 1}};
    f.players.execute(f.uid, "waypoint.discover", {{"sceneId", 1}, {"pointId", 1}});
    f.denied(leave, point, "WAYPOINT_REGION_INSIDE");
    f.players.execute(f.uid, "scene.move", {{"position", {2, 0, 0}}});
    require(f.send(leave, point) == point);
    f.denied(leave, point, "WAYPOINT_REGION_REQUIRED");
    const Json lever{{"source_entity_id", f.uid}, {"target_entity_id", 11}, {"source_name", "intake"}};
    auto bad = lever;
    bad["target_entity_id"] = 12;
    f.denied(trigger, bad, "UNKNOWN_GROUP_TRIGGER");
    bad = lever;
    bad["param1"] = 7;
    f.denied(trigger, bad, "INVALID_FIELDS");
    auto activated = f.send(trigger, lever, true, "GadgetStateNotify");
    require(activated.at("gadget_entity_id") == 11 && activated.at("gadget_state") == 2);
    f.denied(trigger, lever, "ENTITY_ALREADY_USED");

    // Seed old sessions through the same action engine at fixed times so
    // expiry tests do not sleep or depend on host scheduling.
    f.uid = f.db.create_account("swimmer", "test password", 43).uid;
    auto swimmer = f.players.get(f.uid);
    engine.apply(swimmer.state, "avatar.grant", {{"avatarId", 7}}, 100, true);
    engine.apply(swimmer.state, "scene.enter", {{"sceneId", 1}}, 100, false);
    engine.apply(swimmer.state, "scene.move", {{"position", {0, 0, -3}}}, 100, false);
    f.db.save_player(f.uid, swimmer.version, swimmer.state);
    auto down = f.send(drown, {{"entity_id", f.uid}}, true, "LifeStateChangeNotify");
    require(down.at("life_state") == 2 && down.at("die_type") == "PlayerDieType_PLAYER_DIE_DRAWN");
    f.denied(drown, {{"entity_id", f.uid}}, "AVATAR_DOWN");
    f.denied(revive, empty, "ANIMATION_REQUIRED");
    f.denied(animation, {{"die_guid", "7"}, {"reborn_pos", {{"x", 10}}}}, "INVALID_FIELDS");
    f.denied(animation, {{"die_guid", "8"}}, "AVATAR_NOT_OWNED");
    const Json actor{{"die_guid", "7"}};
    require(f.send(animation, actor) == actor);
    f.denied(animation, actor, "ANIMATION_CONFIRMED");
    const auto position = f.send(revive, empty, true, "ScenePlayerLocationNotify");
    require(position.at("scene_id") == 1 && position.at("player_loc_list").front().at("uid") == f.uid);
    require(position.at("player_loc_list").front().at("pos").at("z") == -1);
    f.denied(revive, empty, "AVATAR_NOT_DOWN");
    const Json lift{{"point_id", 61}};
    f.denied(jump, lift, "ENTITY_TOO_FAR");

    f.uid = f.db.create_account("climber", "test password", 44).uid;
    auto climber = f.players.get(f.uid);
    engine.apply(climber.state, "scene.enter", {{"sceneId", 1}}, 100, false);
    engine.apply(climber.state, "scene.interact", {{"entityId", 11}}, 100, false);
    engine.apply(climber.state, "scene.move", {{"position", {4, 0, 0}}}, 103, false);
    engine.apply(climber.state, "scene.interact", {{"entityId", 12}}, 103, false);
    engine.apply(climber.state, "scene.move", {{"position", {7, 0, 0}}}, 103, false);
    f.db.save_player(f.uid, climber.version, climber.state);
    const auto dest = f.send(jump, lift);
    require(dest.at("dest_scene_id") == 2 && dest.at("dest_pos").at("y") == 4);
    require(f.players.get(f.uid).state.at("scene").at("flags").at("104") == true);
    f.denied(jump, lift, "WRONG_SCENE");
    require(f.tested.size() == protocol::handlers::hazards_requests.size());
    for (auto name : protocol::handlers::hazards_requests) require(f.tested.contains(name));
}
