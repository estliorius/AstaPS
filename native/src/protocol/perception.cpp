#include "perception.hpp"
#include <io/xiaohua/domain/bargains.hpp>
#include <io/xiaohua/domain/fireworks.hpp>
#include <io/xiaohua/domain/sculpture.hpp>
#include <io/xiaohua/domain/transit.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/domain/field.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include <set>

namespace io::xiaohua::protocol {
namespace {
using domain::Error;
using domain::Json;
using domain::identifier;
using domain::positive;
using domain::rule_data::fields;
using domain::rule_data::section;
using std::string_view;

Json vector(const Json& location) {
    return {{"x", location.at(0)}, {"y", location.at(1)}, {"z", location.at(2)}};
}

Json object(int id, const Json& row, int type) {
    return {{"entity_id", id}, {"entity_type", type}, {"life_state", 1}, {"name", row.at("name")},
            {"motion_info", {{"pos", vector(row.at("position"))}}}};
}

Json actors(const Json& entities) {
    auto result = Json::array();
    for (const auto& source : entities) {
        const auto id = positive(source.at("id"));
        const bool npc = source.at("kind") == "npc";
        auto entity = object(id, source, npc ? 3 : 4);
        if (npc) {
            entity["npc"] = {{"npc_id", id}};
        } else {
            const auto key = source.value("deviceId", id);
            entity["gadget"] = {{"gadget_id", key}, {"config_id", key}, {"gadget_state", source.at("state")},
                                {"is_enable_interact", source.at("available")}};
        }
        entity["tag_list"] = Json::array({source.at("kind")});
        result.push_back(std::move(entity));
    }
    return result;
}

Json monsters(const Json& enemies) {
    auto result = Json::array();
    for (const auto& source : enemies) {
        const auto id = positive(source.at("id"));
        auto entity = object(id, source, 2);
        entity["monster"] = {{"monster_id", id}, {"config_id", id}};
        // The two local property numbers carry integral life and capacity.
        entity["fight_prop_list"] = Json::array({
            Json{{"prop_type", 1}, {"prop_value", source.at("hp")}},
            Json{{"prop_type", 2}, {"prop_value", source.at("maxHp")}}
        });
        if (source.at("strikeIn") != 0) entity["tag_list"] = Json::array({"windup"});
        result.push_back(std::move(entity));
    }
    return result;
}

constexpr string_view info = "EntityAiSyncNotify";
constexpr string_view threat = "EvtAiSyncCombatThreatInfoNotify";
constexpr string_view cooldown = "EvtAiSyncSkillCdNotify";

std::set<int> selection(string_view request, const Json& input) {
    std::set<int> ids;
    if (request == info) {
        fields(input, {}, {"info_list"});
        if (input.contains("info_list")) {
            for (const auto& entry : handlers::batch(input, "info_list")) {
                fields(entry, {"entity_id"});
                if (!ids.insert(positive(entry.at("entity_id"))).second) throw Error("DUPLICATE_ENTITY");
            }
        }
    } else {
        if (request != threat && request != cooldown) throw Error("UNSUPPORTED_PACKET");
        const auto* key = request == threat ? "combat_threat_info_map" : "ai_cd_map";
        fields(input, {}, {key});
        const auto& entries = section(input, key);
        if (entries.size() > 8) throw Error("INVALID_BATCH");
        for (const auto& [id, value] : entries.items()) {
            fields(value, {});
            ids.insert(identifier(id));
        }
    }
    if (ids.size() > 8) throw Error("INVALID_BATCH");
    return ids;
}

Json status_packet(string_view name, int uid, const Json& enemies, std::set<int> selected) {
    const bool all = selected.empty();
    Json reply = Json::object();
    for (const auto& row : enemies) {
        const auto id = positive(row.at("id"));
        if (!all && selected.erase(id) == 0) continue;
        const auto key = std::to_string(id);
        const bool warning = row.at("strikeIn") != 0;
        const bool alert = row.at("alert") == true;
        if (name == info) {
            reply["info_list"].push_back({{"entity_id", id}, {"has_path_to_target", row.at("path")}});
            if (alert) reply["local_avatar_alerted_monster_list"].push_back(id);
        } else if (name == threat) {
            reply["combat_threat_info_map"][key]["ai_threat_map"][std::to_string(uid)] =
                warning ? 3 : (alert ? 2 : 1);
        } else if (name == cooldown) {
            auto& cds = reply["ai_cd_map"][key];
            cds["skill_cd_map"] = {{"1", row.at("attackIn")}, {"2", row.at("moveIn")}};
            if (warning) cds["skill_group_cd_map"] = {{"1", row.at("strikeIn")}};
        }
    }
    if (!selected.empty()) throw Error("NO_FIELD_TARGET");
    return reply;
}
} // namespace

Json handlers::perception_packet(Context& ctx) {
    const auto ids = selection(ctx.request, ctx.in);
    return status_packet(ctx.request, ctx.uid, domain::field::perception(ctx.read()), ids);
}

// Like the login snapshot this is a replace-all projection. Do not simulate
// time or modify the save while serializing a GET. Every frame comes from
// one committed player version, including the AI and its remaining timers.
std::string Connections::scene_snapshot(const Registry& schema, Access session, const storage::Player& player,
                                        const Json& catalog, Clock::time_point now) {
    if (player.uid != session.uid) throw Error("UID_MISMATCH");
    const auto link = status(session, now);
    if (link.at("phase") != "ready") throw Error("SCENE_NOT_READY");
    const auto& state = player.state;
    const auto& scene = section(state, "scene");
    if (scene.empty()) throw Error("NO_ACTIVE_SCENE");
    const auto scene_id = positive(scene.at("sceneId"));
    const auto& run = section(section(state, "field"), "active");
    const bool fighting = !run.empty();
    const auto& current = fighting ? run : scene;
    const auto timestamp = domain::number(current.at("lastAt"), 0, 253402300799);
    const auto sent = handlers::milliseconds_now();
    const auto head = schema.encode("PacketHead", {{"sent_ms", std::to_string(sent)}});
    std::string output;
    auto append = [&](string_view name, const Json& body) {
        const auto opcode = schema.id(name);
        if (!opcode) throw Error("UNSUPPORTED_PACKET");
        const auto wire = Frame{*opcode, head, schema.encode(name, body)}.serialize();
        if (output.size() + wire.size() > 4 * max_body_bytes) throw Error("SNAPSHOT_TOO_LARGE");
        output.append(wire);
    };
    append("SceneTimeNotify", {{"scene_id", scene_id}, {"scene_time", std::to_string(timestamp * 1000)},
                               {"is_paused", link.at("paused")}});
    const Json location{{"uid", player.uid}, {"pos", vector(current.at("position"))}};
    append("ScenePlayerLocationNotify", {{"scene_id", scene_id}, {"player_loc_list", Json::array({location})}});
    if (fighting) {
        const auto enemies = domain::field::perception(state);
        append("SceneEntityAppearNotify", {{"appear_type", 1}, {"entity_list", monsters(enemies)}});
        for (const auto name : {info, threat, cooldown})
            append(name, status_packet(name, player.uid, enemies, {}));
    } else {
        const auto walls = domain::devices::overlay(state, catalog, sent / 1000);
        auto visible = domain::scenes::visible(state, walls ? *walls : catalog);
        const auto devices = domain::devices::visible(state, catalog, sent / 1000);
        visible.insert(visible.end(), devices.begin(), devices.end());
        append("SceneEntityAppearNotify", {{"appear_type", 1}, {"entity_list", actors(visible)}});
    }
    return output;
}

Json Connections::map_snapshot(Access session, const storage::Player& player, const Json& catalog,
                               Clock::time_point now) {
    if (player.uid != session.uid) throw Error("UID_MISMATCH");
    if (status(session, now).at("phase") != "ready") throw Error("SCENE_NOT_READY");
    const auto& state = player.state;
    const auto& scene = section(state, "scene");
    if (scene.empty()) throw Error("NO_ACTIVE_SCENE");
    if (section(state, "field").contains("active")) throw Error("FIELD_IN_PROGRESS");
    const auto at = handlers::milliseconds_now() / 1000;
    const auto adjusted = domain::devices::overlay(state, catalog, at);
    // Each projection uses the same immutable player and wall-clock second.
    // The public catalogue contains neither the shop floor price nor scripts.
    return {{"uid", player.uid}, {"version", player.version}, {"sceneId", positive(scene.at("sceneId"))},
            {"position", scene.at("position")}, {"at", at},
            {"entities", domain::scenes::visible(state, adjusted ? *adjusted : catalog)},
            {"devices", domain::devices::visible(state, catalog, at)},
            {"offers", domain::bargains::available(state, catalog, at)},
            {"fireworks", domain::fireworks::visible(state, catalog, at)},
            {"sculptures", domain::sculpture::visible(state, catalog, at)},
            {"transit", domain::transit::visible(state, catalog, at)}};
}
} // namespace io::xiaohua::protocol
