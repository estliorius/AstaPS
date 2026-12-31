#include <io/xiaohua/protocol/connection.hpp>
#include "handlers.hpp"

namespace io::xiaohua::protocol {
namespace {
using namespace handlers;
Json roster(const Json& state, const Json& world) {
    Json out = Json::object();
    const auto& gear = section(state, "equipment");
    for (const auto& [key, member] : section(world, "avatars").items()) {
        out["avatar_list"].push_back(avatar_view(member, identifier(key), gear));
    }
    for (const auto& [key, team] : section(world, "teams").items()) {
        auto& view = out["avatar_team_map"][key];
        view = {{"team_name", team.value("name", "")}};
        for (const auto& id : team.at("avatarIds"))
            view["avatar_guid_list"].push_back(std::to_string(positive(id)));
    }
    out["cur_avatar_team_id"] = world.value("activeTeamId", 0);
    out["choose_avatar_guid"] = std::to_string(world.value("activeAvatarId", 0));
    return out;
}

Json arrival(const Json& state, const Json& world, const Json& catalog, const Json& link, const storage::Player& player) {
    auto position = Json::array({0, 0, 0});
    std::int32_t id = 1;
    const auto& scene = section(state, "scene");
    const auto& location = !scene.empty() ? scene : section(world, "location");
    const auto& scenes = section(catalog, "scenes");
    if (location.contains("sceneId") && location.contains("position")) {
        id = positive(location.at("sceneId"));
        position = location.at("position");
    } else {
        for (const auto& [key, def] : scenes.items()) {
            if (def.value("gateOnly", false) || !section(def, "requiresFlags").empty()) continue;
            id = identifier(key);
            position = def.at("spawn");
            break;
        }
    }
    return {{"scene_id", id}, {"enter_scene_token", link.at("enterSceneToken")}, {"target_uid", player.uid},
            {"create_player_uid", player.uid}, {"is_first_login_enter_scene", !link.at("reconnect").get<bool>()},
            {"pos", {{"x", position.at(0)}, {"y", position.at(1)}, {"z", position.at(2)}}}};
}
} // namespace

std::string Connections::snapshot(const Registry& schema, Access session, const storage::Player& player,
                                  const Json& catalog, Clock::time_point now) {
    if (session.uid != player.uid) throw Error("UID_MISMATCH");
    const auto link = status(session, now);
    if (link.at("phase") == "connected") throw Error("LOGIN_REQUIRED");
    const auto& state = player.state;
    const auto& world = section(state, "world");
    const auto stamp = std::to_string(milliseconds_now());
    const auto head = schema.encode("PacketHead", {{"sent_ms", stamp}});
    std::string output;
    const auto push = [&](std::string_view name, const Json& body) {
        const auto id = schema.id(name);
        if (!id) throw Error("UNSUPPORTED_PACKET");
        auto bytes = Frame{*id, head, schema.encode(name, body)}.serialize();
        if (output.size() + bytes.size() > 4 * max_body_bytes) throw Error("SNAPSHOT_TOO_LARGE");
        output.append(bytes);
    };
    push("PlayerDataNotify", {{"nick_name", state.at("profile").at("nickname")}, {"server_time", stamp}});
    push("PlayerTimeNotify", {{"server_time", stamp}, {"is_paused", link.at("paused")}});
    Json store = {{"store_type", 1}};
    for (const auto& [key, amount] : state.at("inventory").items())
        store["item_list"].push_back({{"item_id", identifier(key)}, {"guid", key},
                                      {"material", {{"count", positive(amount)}}}});
    push("PlayerStoreNotify", store);
    push("AvatarDataNotify", roster(state, world));
    Json quests = Json::object();
    for (const auto& [key, entry] : section(world, "quests").items()) {
        quests["quest_list"].push_back({{"quest_id", identifier(key)}, {"state", entry.contains("completedAt") ? 3 : 2},
            {"start_time", entry.at("startedAt")}, {"finish_progress_list", Json::array({entry.at("progress")})}});
    }
    push("QuestListNotify", quests);
    Json achievements = Json::object();
    for (const auto& [key, entry] : section(world, "achievements").items()) {
        achievements["achievement_list"].push_back({{"id", identifier(key)}, {"total_progress", entry.at("target")},
            {"cur_progress", entry.at("progress")}, {"finish_timestamp", entry.value("completedAt", std::int64_t(0))},
            {"status", entry.contains("claimedAt") ? 3 : entry.contains("completedAt") ? 2 : 1}});
    }
    push("AchievementAllDataNotify", achievements);
    push("PlayerEnterSceneNotify", arrival(state, world, catalog, link, player));
    return output;
}
} // namespace io::xiaohua::protocol
