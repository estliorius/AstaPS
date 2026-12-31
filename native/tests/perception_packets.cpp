#include "packet_fixture.hpp"
#include "../src/protocol/perception.hpp"
#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/domain/field.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include <map>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace {
using Fixture = PacketFixture<false>;
using Batch = std::map<std::string, Json, std::less<>>;
constexpr auto info = "EntityAiSyncNotify", cooldown = "EvtAiSyncSkillCdNotify";
constexpr auto threat = "EvtAiSyncCombatThreatInfoNotify", appear = "SceneEntityAppearNotify";

template<class Function>
void deny(string_view code, Function fn, std::source_location where = std::source_location::current()) {
    try { fn(); }
    catch (const domain::Error& error) {
        require(code == error.what(), where);
        return;
    }
    require(false, where);
}

Batch decode(const protocol::Registry& registry, string_view wire) {
    Batch result;
    std::string stamp;
    while (!wire.empty()) {
        require(wire.size() >= 12);
        auto read = [&](int offset, int count) {
            std::size_t value{};
            while (count-- > 0) value = (value << 8) + static_cast<unsigned char>(wire.at(offset++));
            return value;
        };
        const auto length = 12 + read(4, 2) + read(6, 4);
        auto packet = protocol::Frame::parse(wire.substr(0, length));
        if (stamp.empty()) stamp = packet.header;
        require(stamp == packet.header);
        const std::string key(registry.name(packet.opcode).value());
        require(result.emplace(key, registry.decode(key, packet.body)).second);
        wire.remove_prefix(length);
    }
    return result;
}

bool present(const Batch& batch, int id) {
    for (const auto& entity : batch.at(appear).at("entity_list"))
        if (entity.at("entity_id") == id) return true;
    return false;
}

void views(Fixture& f) {
    const Json config = Json::parse(R"({"version":"7.3.0","editions":{"CN":[{"name":"east"}]}})");
    const Json input{{"edition", "CN"}, {"region", "east"}, {"version", "7.3.0"}};
    const std::string token(64, 'a');
    const protocol::Access session{f.uid, 10001, token};
    protocol::Connections links(config);
    auto scene = [&]() {
        const auto saved = f.players.get(f.uid);
        const auto raw = links.scene_snapshot(f.registry, session, saved, f.players.catalog());
        require(raw.find(token) == raw.npos && raw.find("pendingRewards") == raw.npos);
        require(f.players.get(f.uid).version == saved.version);
        return decode(f.registry, raw);
    };
    links.begin(session, input);
    deny("SCENE_NOT_READY", scene);
    links.web(session, input);
    deny("NO_ACTIVE_SCENE", scene);
    auto wrong = f.players.get(f.uid);
    ++wrong.uid;
    deny("UID_MISMATCH", [&] { links.scene_snapshot(f.registry, session, wrong, f.players.catalog()); });
    f.denied(info, empty, "NO_ACTIVE_FIELD");
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    auto act = [&](string_view op, const Json& args) { f.players.execute(f.uid, op, args); };
    act("scene.enter", {{"sceneId", 1}});
    auto world = scene();
    require(world.size() == 3 && present(world, 11) && !present(world, 31));
    require(world.at("ScenePlayerLocationNotify").at("player_loc_list")[0].at("uid") == f.uid);
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 1}}}});
    act("devices.place", {{"deviceId", 601}});
    const auto handle = f.players.get(f.uid).state.at("devices").at("lastEntityId").get<int>();
    const auto lamp = scene();
    require(present(lamp, handle));
    for (const auto& entity : lamp.at(appear).at("entity_list")) {
        if (entity.at("entity_id") != handle) continue;
        require(entity.at("gadget").at("config_id") == 601 && entity.at("gadget").at("gadget_state") == 2);
    }
    act("devices.remove", {{"entityId", handle}});
    require(!present(scene(), handle));
    act("story.start", {{"storyId", 4}});
    require(!present(scene(), 31));
    const Json actor{{"entityId", 31}, {"storyId", 4}, {"stageId", 1}};
    act("scene.spawn", actor);
    require(present(scene(), 31));
    act("scene.despawn", actor);
    require(!present(scene(), 31));
    act("scene.spawn", actor);
    act("scene.interact", {{"entityId", 31}});
    require(!present(scene(), 31));

    act("field.start", {{"fieldId", 1}, {"avatarId", 7}});
    const auto active = scene();
    require(active.size() == 6 && present(active, 111) && !present(active, 11));
    require(f.send(info) == active.at(info));
    require(f.send(threat) == active.at(threat));
    require(f.send(cooldown) == active.at(cooldown));
    require(active.at(info).at("info_list")[0].at("has_path_to_target") == true);
    const Json filter{{"entity_id", 111}};
    require(f.send(info, {{"info_list", Json::array({filter})}}) == active.at(info));
    require(f.send(cooldown, {{"ai_cd_map", {{"111", empty}}}}) == active.at(cooldown));
    f.denied(info, {{"info_list", {filter, filter}}}, "DUPLICATE_ENTITY");
    f.denied(info, {{"info_list", Json::array({Json{{"entity_id", 42}}})}}, "NO_FIELD_TARGET");
    f.denied(info, {{"local_avatar_alerted_monster_list", {111}}}, "INVALID_FIELDS");
    f.denied(threat, {{"combat_threat_info_map", {{"111", {{"ai_threat_map", {{"7", 2}}}}}}}}, "INVALID_FIELDS");
    f.denied(cooldown, {{"ai_cd_map", {{"111", {{"skill_cd_map", {{"1", 1}}}}}}}}, "INVALID_FIELDS");

    act("field.move", {{"position", {1, 0, 0}}});
    // Simulate a saved turn. Read paths must report the exact committed
    // warning without running server time forward or changing enemy stats.
    const auto rules = f.players.catalog();
    f.db.update_player(f.uid, [&](Json& state) {
        auto& run = state["field"]["active"];
        const auto now = domain::number(run.at("lastAt"), 0, 253402300799);
        domain::Signals signals;
        require(domain::field::apply(state, "field.tick", empty, rules, now + 1, false, signals));
    });
    const auto warning = scene();
    require(warning.at(threat).at("combat_threat_info_map").at("111").at("ai_threat_map").at("42") == 3);
    require(warning.at(cooldown).at("ai_cd_map").at("111").at("skill_group_cd_map").at("1") == 3);
    require(warning.at(info).at("local_avatar_alerted_monster_list") == Json::array({111}));
    require(warning.at(appear).at("entity_list")[0].at("tag_list") == Json::array({"windup"}));
    require(warning == scene());
    links.close(session);
    deny("CONNECTION_REQUIRED", scene);
}
} // namespace

int main() {
    auto rules = examples({"scenes.json", "scenarios.json", "field.json", "devices.json"});
    rules["field"]["1"]["enemies"][0]["moveEvery"] = 10;
    Fixture f(rules);
    views(f);
    for (auto name : protocol::handlers::perception_requests) require(f.tested.contains(name));
}
