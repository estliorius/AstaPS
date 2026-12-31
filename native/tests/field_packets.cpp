#include "../src/protocol/field.hpp"
#include "packet_fixture.hpp"

#include <openssl/evp.h>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
using domain::Json;
using Fixture = PacketFixture<>;

std::string bytes(const std::string& input) {
    std::string result(4 * ((input.size() + 2) / 3) + 1, '\0');
    int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(result.data()),
                                  reinterpret_cast<const unsigned char*>(input.data()),
                                  static_cast<int>(input.size()));
    require(written > 0);
    result.resize(static_cast<std::size_t>(written));
    return result;
}

Json motion(int uid, double x, double z = 0) {
    return {{"entity_id", uid}, {"motion_info", {{"pos", {{"x", x}, {"z", z}}}}}};
}

Json run(const Fixture& f) { return f.players.get(f.uid).state.at("field").at("active"); }

void start(Fixture& f) {
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.players.execute(f.uid, "field.start", {{"fieldId", 1}, {"avatarId", 7}});
}

void aim(Fixture& f) {
    const Json me{{"entity_id", f.uid}}, east{{"entity_id", f.uid}, {"focus_forward", {{"x", 0.5}}}};
    const Json west{{"entity_id", f.uid}, {"focus_forward", {{"x", -1}}}};
    const Json burst{{"caster_id", f.uid}, {"skill_id", 2}};
    const Json target{{"evt_set_attack_target_info", {{"entity_id", f.uid}, {"attack_target_id", 111}}}};
    const Json sight{{"monster_id", 111}};
    const Json calm{{"avatar_entity_id", f.uid}, {"monster_entity_list", {111}}};
    auto alert = calm;
    alert["is_alert"] = 1;

    f.denied("SeeMonsterReq", sight, "NO_ACTIVE_FIELD");
    f.denied("EntityForceSyncReq", motion(13, 1), "UID_MISMATCH");
    f.denied("EntityForceSyncReq", motion(f.uid, 0.5), "INVALID_POSITION");
    f.denied("EntityForceSyncReq", motion(f.uid, 0), "NO_ACTIVE_SCENE");
    start(f);
    f.denied("SeeMonsterReq", {{"monster_id", 999}}, "NO_FIELD_TARGET");
    require(f.send("SeeMonsterReq", sight) == empty);
    require(run(f).at("observed").at("111").at("hp") == 32);
    f.denied("MonsterAlertChangeNotify", alert, "ALERT_MISMATCH");
    require(f.send("MonsterAlertChangeNotify", calm) == calm);
    f.denied("EvtAvatarUpdateFocusNotify", west, "NOT_FOCUSED");
    f.denied("EvtAvatarEnterFocusNotify", {{"entity_id", f.uid}, {"focus_forward", {{"z", 2}}}}, "INVALID_FOCUS");
    require(f.send("EvtAvatarEnterFocusNotify", west) == west);
    f.denied("EvtDoSkillSuccNotify", burst, "NO_FIELD_TARGET");
    f.denied("EvtDoSkillSuccNotify", {{"caster_id", 43}, {"skill_id", 1}}, "UID_MISMATCH");
    f.denied("EvtDoSkillSuccNotify", {{"caster_id", f.uid}, {"skill_id", 5}}, "OUT_OF_RANGE");
    require(f.send("EvtAvatarUpdateFocusNotify", east) == east);
    require(run(f).at("focus") == Json::array({500000, 0, 0}));
    require(f.send("EvtAvatarExitFocusNotify", me) == me);
    f.denied("EntityForceSyncReq", motion(f.uid, 2), "INVALID_FIELD_STEP");
    require(f.send("EntityForceSyncReq", motion(f.uid, 1)) == me);
    require(run(f).at("position") == Json::array({1, 0, 0}));
    require(f.send("EvtSetAttackTargetNotify", target) == target);
    require(run(f).at("lock") == 111);
    require(f.send("EvtDoSkillSuccNotify", burst) == burst);
    const auto state = f.players.get(f.uid).state;
    require(state.at("field").at("last").at("result") == "win");
    require(state.at("inventory") == Json{{"101", 1}, {"102", 2}});
    f.denied("EvtDoSkillSuccNotify", burst, "NO_ACTIVE_FIELD");
    require(f.send("EntityForceSyncReq", motion(f.uid, 1)) == me);
    require(f.players.get(f.uid).state.at("scene").at("position") == Json::array({1, 0, 0}));
}

void invocations(Fixture& f) {
    start(f);
    const auto command = "CombatInvocationsNotify";
    const auto request = [](const Json& entries) {
        return Json{{"client_sequence_id", 7}, {"invoke_list", entries}};
    };
    const Json move{{"argument_type", 7}, {"combat_data", bytes(f.registry.encode("EntityMoveInfo", motion(f.uid, 1)))}};
    const auto select = [&](int uid, int enemy) {
        return Json{{"argument_type", 4}, {"combat_data", bytes(f.registry.encode(
            "EvtSetAttackTargetInfo", {{"entity_id", uid}, {"attack_target_id", enemy}}))}};
    };
    const auto target = select(f.uid, 111);
    Json bad{{"argument_type", 4}, {"combat_data", bytes("\xff")}};
    f.denied(command, request({move, bad}), "INVALID_INVOCATION");
    bad["combat_data"] = bytes(std::string(500, 'x'));
    f.denied(command, request({bad}), "INVALID_INVOCATION");
    bad["argument_type"] = 1;
    f.denied(command, request({move, bad}), "UNSUPPORTED_INVOCATION");
    f.denied(command, request({move, select(f.uid, 999)}), "NO_FIELD_TARGET");
    f.denied(command, request({select(7, 111), move}), "UID_MISMATCH");
    f.denied(command, request({target, target}), "UNSUPPORTED_INVOCATION");
    f.denied(command, request({target, target, move}), "INVALID_BATCH");
    require(run(f).at("position") == Json::array({0, 0, 0}));
    require(!run(f).contains("lock"));
    require(f.send(command, request({move, target})) == Json{{"client_sequence_id", 7}});
    require(run(f).at("position") == Json::array({1, 0, 0}));
    require(run(f).at("lock") == 111);
}
} // namespace

int main() {
    auto rules = examples({"scenes.json", "field.json"});
    // Keep synchronization tests independent of machine speed.
    rules["field"]["1"]["enemies"][0]["moveEvery"] = 10;
    Fixture f(rules), g(rules);
    aim(f);
    invocations(g);
    f.tested.merge(g.tested);
    require(f.tested.size() == protocol::handlers::field_requests.size());
    for (auto name : protocol::handlers::field_requests) require(f.tested.contains(name));
}
