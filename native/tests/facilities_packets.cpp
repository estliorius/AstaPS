#include "packet_fixture.hpp"
#include "../src/protocol/facilities.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"scenes.json", "housing.json", "facilities.json", "combat.json"}));
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 12}}}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    constexpr auto reserve = "EvtAvatarLockChairReq";
    constexpr auto sit = "EvtAvatarSitDownNotify";
    constexpr auto stand = "EvtAvatarStandUpNotify";
    constexpr auto tree = "HitTreeNotify";
    constexpr auto info = "GetHomeExchangeWoodInfoReq";
    constexpr auto create = "CreateVehicleReq";
    constexpr auto interact = "VehicleInteractReq";
    const Json chair{{"chair_id", "61"}, {"position", empty}, {"direction", 90}};
    f.denied(reserve, {{"chair_id", "61"}, {"position", {{"x", 1}}}}, "INVALID_POSITION");
    auto held = f.send(reserve, chair);
    require(held.at("entity_id") == f.uid && held.at("chair_id") == "61");
    auto bad = held;
    bad["entity_id"] = f.uid + 1;
    f.denied(sit, bad, "UID_MISMATCH");
    bad = held;
    bad["direction"] = 30;
    f.denied(sit, bad, "INVALID_DIRECTION");
    require(f.send(sit, held) == held);
    const Json encounter{{"encounterId", 1}, {"avatarId", 7}};
    auto blocked = [&](string_view name, const Json& args) {
        const auto before = f.players.get(f.uid);
        try {
            f.players.execute(f.uid, name, args, before.version);
            require(false);
        } catch (const domain::Error& error) {
            require(string_view(error.what()) == "FACILITY_OCCUPIED");
            const auto after = f.players.get(f.uid);
            require(before.version == after.version && before.state == after.state);
        }
    };
    blocked("scene.move", {{"position", {1, 0, 0}}});
    blocked("combat.start", encounter);
    const Json hit{{"tree_type", 71}, {"tree_pos", {{"z", 2}}}};
    f.denied(tree, hit, "FACILITY_OCCUPIED");
    held.erase("position");
    require(f.send(stand, held) == held);
    f.denied(stand, held, "CHAIR_NOT_RESERVED");
    bad = hit;
    bad["drop_pos"] = {{"x", 3}};
    f.denied(tree, bad, "INVALID_POSITION");
    bad = hit;
    bad["tree_pos"] = {{"z", 2.25}};
    f.denied(tree, bad, "INVALID_POSITION");
    require(f.send(tree, hit).at("drop_pos") == hit.at("tree_pos"));
    f.denied(tree, hit, "TREE_COOLDOWN");
    require(f.players.get(f.uid).state.at("inventory").at("42") == 2);

    f.players.execute(f.uid, "home.enter", empty);
    f.players.execute(f.uid, "facilities.exchange", {{"itemId", 42}, {"count", 2}});
    auto offer = f.send(info, empty, false).at("wood_info_list").front();
    require(offer.at("MHGBBALLLOG") == 42 && offer.at("FJEFLFODENL") == 2 &&
            offer.at("exchange_limit") == 5 && offer.contains("next_refresh_time"));
    const Json spawn{{"vehicle_id", 81}, {"scene_point_id", 1}};
    bad = spawn;
    bad["pos"] = {{"x", 4}};
    f.denied(create, bad, "INVALID_POSITION");
    const auto car = f.send(create, spawn);
    require(car.at("vehicle_id") == 81 && car.at("entity_id") == 1000001);
    Json ride{{"entity_id", car.at("entity_id")}, {"interact_type", "VehicleInteractType_VEHICLE_INTERACT_IN"}};
    bad = ride;
    bad["pos"] = 2;
    f.denied(interact, bad, "INVALID_VEHICLE_ACTION");
    auto actor = f.send(interact, ride).at("member");
    require(actor.at("uid") == f.uid && actor.at("avatar_guid") == "7");
    blocked("team.switch", {{"avatarId", 7}});
    blocked("combat.start", encounter);
    f.players.execute(f.uid, "facilities.ride", {{"entityId", car.at("entity_id")}, {"stationId", 3}});
    ride["interact_type"] = "VehicleInteractType_VEHICLE_INTERACT_OUT";
    ride["_is_need_destroy"] = true;
    require(f.send(interact, ride).at("_vehicle_pos").at("x") == 7);
    f.denied(interact, ride, "UNKNOWN_VEHICLE");
    f.players.execute(f.uid, "combat.start", encounter);
    f.denied(reserve, chair, "BATTLE_IN_PROGRESS");
    require(f.tested.size() == protocol::handlers::facilities_requests.size());
    for (auto request : protocol::handlers::facilities_requests) require(f.tested.contains(request));
}
