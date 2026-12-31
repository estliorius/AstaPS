#include "packet_fixture.hpp"
#include "../src/protocol/abilities.hpp"
#include "../src/protocol/binary.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace {
using Fixture = PacketFixture<>;
constexpr auto prepare = "ClientAbilityInitFinishNotify", combine = "ClientAbilitiesInitFinishCombineNotify";
constexpr auto change = "ClientAbilityChangeNotify", use = "AbilityInvocationsNotify";
constexpr auto motion = "EvtBulletMoveNotify", hit = "EvtBulletHitNotify", stop = "EvtBulletDeactiveNotify";
void start(Fixture& f) {
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.players.execute(f.uid, "field.start", {{"fieldId", 1}, {"avatarId", 7}});
}

Json choices(int uid, std::initializer_list<int> ids) {
    auto list = Json::array();
    for (auto id : ids) list.push_back({{"argument_type", 13}, {"head", {{"instanced_ability_id", id}}}});
    return {{"entity_id", uid}, {"invokes", std::move(list)}};
}

Json invoke(int uid, int skill) {
    const Json entry{{"argument_type", 50}, {"entity_id", uid}, {"event_id", 1},
                     {"head", {{"instanced_ability_id", skill}, {"target_id", 111}}}};
    return {{"invokes", Json::array({entry})}};
}

void prepare_and_cast(Fixture& f) {
    f.denied(prepare, choices(7, {1, 2}), "UID_MISMATCH");
    f.denied(prepare, choices(f.uid, {1, 2}), "NO_ACTIVE_FIELD");
    start(f);
    const auto loadout = choices(f.uid, {1, 5});
    f.denied(prepare, choices(f.uid, {5, 5}), "DUPLICATE_ABILITY");
    f.denied(use, invoke(f.uid, 5), "ABILITIES_NOT_BOUND");
    f.send(prepare, loadout);
    f.denied(prepare, loadout, "ABILITIES_ALREADY_BOUND");
    f.denied(use, invoke(f.uid, 2), "ABILITY_NOT_EQUIPPED");
    f.denied(use, invoke(7, 5), "UID_MISMATCH");
    auto forged = invoke(f.uid, 5);
    forged["invokes"][0]["is_ignore_auth"] = true;
    f.denied(use, forged, "INVALID_FIELDS");
    forged["invokes"][0].erase("is_ignore_auth");
    forged["invokes"][0]["argument_type"] = 13;
    f.denied(use, forged, "UNSUPPORTED_INVOCATION");
    f.db.update_player(f.uid, [](Json& state) { state["field"]["active"]["rebindAt"] = 0; });
    f.send(change, choices(f.uid, {2, 5}));
    f.send(use, invoke(f.uid, 2));
    require(f.players.get(f.uid).state.at("field").at("last").at("result") == "win");
}

void projectile(Fixture& f) {
    start(f);
    const Json entry = choices(f.uid, {1, 5, 6});
    f.denied(combine, {{"entity_invoke_list", {entry, entry}}}, "INVALID_BATCH");
    f.send(combine, {{"entity_invoke_list", Json::array({entry})}});
    const Json move{{"entity_id", 1}, {"cur_pos", empty}};
    f.denied(motion, move, "PROJECTILE_MISMATCH");
    // Cast and receipt share the same server tick, even across a second boundary.
    const auto packet = [&](string_view name, const Json& data) {
        return Json{{"message_id", f.registry.id(name).value()},
                    {"body", protocol::binary::base64(f.registry.encode(name, data))}};
    };
    auto commands = Json::array({packet(use, invoke(f.uid, 5)), packet(motion, move)});
    const auto reply = f.send("UnionCmdNotify", {{"cmd_list", commands}});
    require(reply.at("cmd_list")[1].at("message_id") == f.registry.id(motion).value());
    f.tested.erase("UnionCmdNotify");
    f.tested.emplace(motion);

    // Simulate reconnect sometime after the impact, without sleeping.
    f.db.update_player(f.uid, [](Json& state) {
        auto& run = state["field"]["active"];
        for (const auto* field : {"lastAt", "startedAt", "deadline"})
            run[field] = domain::number(run.at(field), 5, 253402300799) - 5;
    });
    const Json impact{{"entity_id", 1}, {"hit_entity_id", 111}, {"hit_point", {{"x", 2}}}};
    auto mismatch = impact;
    mismatch["hit_entity_id"] = 112;
    f.denied(hit, mismatch, "PROJECTILE_MISMATCH");
    require(f.send(hit, impact) == impact);
    f.denied(hit, impact, "PROJECTILE_ALREADY_REPORTED");
    const Json ended{{"entity_id", 1}, {"disappear_pos", {{"x", 2}}}};
    require(f.send(stop, ended) == ended);
    f.denied(stop, ended, "PROJECTILE_ALREADY_REPORTED");
    auto result = f.players.get(f.uid).state;
    require(result.at("field").at("last").at("seconds") == 2);
    require(result.at("inventory") == Json{{"101", 1}, {"102", 2}});
}
} // namespace

int main() {
    auto rules = examples({"scenes.json", "field.json"});
    rules["field"]["1"]["enemies"][0]["moveEvery"] = 10;
    Fixture a(rules), b(rules);
    prepare_and_cast(a);
    projectile(b);
    a.tested.merge(b.tested);
    for (auto name : protocol::handlers::abilities_requests) require(a.tested.contains(name));
}
