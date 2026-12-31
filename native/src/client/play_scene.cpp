#include "snapshot.hpp"

#include <cmath>
#include <set>

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;

std::uint32_t id(const Json& value) {
    require(value.is_number_unsigned() && value > 0 && value <= INT32_MAX, "INVALID_SCENE_ID");
    return value.get<std::uint32_t>();
}

// Positions and HP use protobuf floats but are integral in this server.
// Protobuf omits scalar zeroes, including axes of a vector at the origin.
int scalar(const Json& value, int minimum, int maximum) {
    require(value.is_number(), "INVALID_SCENE_NUMBER");
    const auto n = value.get<double>();
    require(std::isfinite(n) && n == std::trunc(n) && n >= minimum && n <= maximum, "INVALID_SCENE_NUMBER");
    return static_cast<int>(n);
}

Json location(const Json& pos) {
    require(pos.is_object(), "INVALID_SCENE_POSITION");
    auto result = Json::array();
    for (const auto* axis : {"x", "y", "z"})
        result.push_back(pos.contains(axis) ? scalar(pos.at(axis), -1'000'000, 1'000'000) : 0);
    return result;
}

Json enemy(const Json& entity) {
    require(entity.at("entity_type") == "ProtEntityType_PROT_ENTITY_MONSTER", "INVALID_SCENE_ENTITY");
    const auto& properties = entity.at("fight_prop_list");
    require(properties.is_array() && properties.size() == 2, "INVALID_SCENE_HP");
    int hp = 0, maximum = 0;
    for (const auto& item : properties) {
        const auto value = scalar(item.at("prop_value"), 1, 1'000'000);
        if (item.at("prop_type") == 1) hp = value;
        if (item.at("prop_type") == 2) maximum = value;
    }
    require(hp > 0 && maximum >= hp, "INVALID_SCENE_HP");
    const auto& monster = entity.at("monster");
    require(monster.at("monster_id") == entity.at("entity_id") &&
            monster.at("config_id") == entity.at("entity_id"), "INVALID_SCENE_ENTITY");
    const auto tags = entity.value("tag_list", Json::array());
    require(tags.empty() || tags == Json::array({"windup"}), "INVALID_SCENE_ENTITY");
    return {{"kind", "enemy"}, {"templateId", id(monster.at("monster_id"))},
            {"hp", hp}, {"maxHp", maximum}, {"windup", !tags.empty()}};
}

Json actor(const Json& entity) {
    if (entity.at("entity_type") == "ProtEntityType_PROT_ENTITY_NPC") {
        require(entity.at("npc").at("npc_id") == entity.at("entity_id"), "INVALID_SCENE_ENTITY");
        return {{"kind", "npc"}, {"templateId", id(entity.at("npc").at("npc_id"))}};
    }
    require(entity.at("entity_type") == "ProtEntityType_PROT_ENTITY_GADGET", "INVALID_SCENE_ENTITY");
    const auto& gadget = entity.at("gadget");
    // A device's runtime entity handle can differ from its template ID.
    require(gadget.at("config_id") == gadget.at("gadget_id"), "INVALID_SCENE_ENTITY");
    return {{"kind", "gadget"}, {"templateId", id(gadget.at("gadget_id"))},
            {"state", id(gadget.at("gadget_state"))}, {"interactive", gadget.value("is_enable_interact", false)}};
}

void project_ai(SnapshotReader& frames, Json& entities, const std::string& owner) {
    const auto info = frames.read("EntityAiSyncNotify");
    const auto threats = frames.read("EvtAiSyncCombatThreatInfoNotify").at("combat_threat_info_map");
    const auto timers = frames.read("EvtAiSyncSkillCdNotify").at("ai_cd_map");
    const auto& paths = info.at("info_list");
    require(!entities.empty() && entities.size() <= 8 && paths.size() == entities.size() &&
            threats.size() == entities.size() && timers.size() == entities.size(), "INCONSISTENT_SCENE_AI");

    std::set<std::string> alerted;
    if (info.contains("local_avatar_alerted_monster_list")) {
        for (const auto& value : info.at("local_avatar_alerted_monster_list")) {
            const auto key = std::to_string(id(value));
            require(entities.contains(key) && alerted.emplace(key).second, "INCONSISTENT_SCENE_AI");
        }
    }
    for (const auto& path : paths) {
        const auto key = std::to_string(id(path.at("entity_id")));
        require(entities.contains(key) && threats.contains(key) && timers.contains(key), "INCONSISTENT_SCENE_AI");
        auto& target = entities.at(key);
        require(!target.contains("path"), "INCONSISTENT_SCENE_AI");
        target["path"] = path.value("has_path_to_target", false);
        target["alert"] = alerted.contains(key);
        const auto& threat = threats.at(key).at("ai_threat_map");
        require(threat.size() == 1 && threat.contains(owner), "SCENE_UID_MISMATCH");
        const auto level = id(threat.at(owner));
        const bool warning = target.at("windup").get<bool>();
        const auto& cooldown = timers.at(key);
        require(level <= 3 && (level == 3) == warning && (level >= 2) == alerted.contains(key) &&
                warning == cooldown.contains("skill_group_cd_map"), "INCONSISTENT_SCENE_AI");
        target["threat"] = warning ? "windup" : level == 2 ? "range" : "chase";
        const auto& skills = cooldown.at("skill_cd_map");
        require(skills.size() == 2 && skills.contains("1") && skills.contains("2"), "INCONSISTENT_SCENE_AI");
        target["attackIn"] = scalar(skills.at("1"), 0, INT32_MAX);
        target["moveIn"] = scalar(skills.at("2"), 0, INT32_MAX);
        if (warning) {
            const auto& strike = cooldown.at("skill_group_cd_map");
            require(strike.size() == 1 && strike.contains("1"), "INCONSISTENT_SCENE_AI");
            target["strikeIn"] = id(strike.at("1"));
        }
    }
}
} // namespace

Json scene_view(const protocol::Registry& schema, std::uint32_t uid, const kcp::Response& reply,
                std::int64_t revision) {
    if (reply.status != 200) rejected(reply.status, reply.body);
    if (!reply.revision || *reply.revision < 0) throw Rejected{"INVALID_REVISION"};
    if (*reply.revision != revision) throw Rejected{"VERSION_CHANGED", true};
    try {
        SnapshotReader frames(schema, reply.body);
        const auto time = frames.read("SceneTimeNotify");
        const auto where = frames.read("ScenePlayerLocationNotify");
        const auto appear = frames.read("SceneEntityAppearNotify");
        const bool field = !frames.empty();
        const auto scene = id(time.at("scene_id"));
        const auto text = time.value("scene_time", std::string("0"));
        std::uint64_t scene_ms{};
        const auto end = text.data() + text.size();
        const auto [pos, ec] = std::from_chars(text.data(), end, scene_ms);
        require(ec == std::errc{} && pos == end && scene_ms <= 253402300799000ULL && scene_ms % 1000 == 0,
                "INVALID_SCENE_TIME");
        require(where.at("scene_id") == scene, "INCONSISTENT_SCENE");
        const auto& players = where.at("player_loc_list");
        require(players.size() == 1 && players.front().at("uid") == uid, "SCENE_UID_MISMATCH");
        require(appear.at("appear_type") == "VisionType_VISION_MEET", "INVALID_SCENE_ENTITY");

        auto entities = Json::object();
        if (appear.contains("entity_list")) {
            const auto& list = appear.at("entity_list");
            require(list.size() <= (field ? 8U : 1024U + 16U), "INVALID_SCENE_ENTITY");
            for (const auto& entry : list) {
                const auto key = std::to_string(id(entry.at("entity_id")));
                require(!entities.contains(key) && entry.at("life_state") == 1, "INVALID_SCENE_ENTITY");
                auto& view = entities[key] = field ? enemy(entry) : actor(entry);
                view["position"] = location(entry.at("motion_info").at("pos"));
            }
        }
        if (field) project_ai(frames, entities, std::to_string(uid));
        require(frames.empty(), "TRAILING_SNAPSHOT");
        return {{"scene", scene}, {"sceneTimeMs", scene_ms}, {"sceneFrames", field ? 6 : 3}, {"paused", time.value("is_paused", false)},
                {"position", location(players.front().at("pos"))}, {"entities", std::move(entities)}};
    } catch (const Failure& error) {
        // A rejected read cannot have mutated player state. Preserve the
        // diagnostic and let the operator continue without publishing a part.
        throw Rejected{error.code};
    } catch (const std::invalid_argument&) {
        throw Rejected{"INVALID_SCENE_FRAME"};
    } catch (const Json::exception&) {
        throw Rejected{"INVALID_SCENE_DATA"};
    }
}
} // namespace io::xiaohua::client::detail
