#include "coop.hpp"
#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace io::xiaohua::protocol {
namespace {
using namespace handlers;
using domain::rule_data::fields;
using Point = std::pair<std::int32_t, std::int32_t>;

Point location(std::int32_t dungeon, const Json& definition) {
    return {definition.value("sceneId", 1), definition.value("pointId", dungeon)};
}

const Json& definition(const Json& catalog, std::int32_t dungeon) {
    const auto& entries = catalog.at("dungeons");
    auto it = entries.find(std::to_string(dungeon));
    if (it == entries.end()) throw Error("UNKNOWN_DUNGEON");
    return *it;
}

void same(const Json& input, string_view key, std::int32_t value) {
    if (input.contains(key) && id(input, key) != value) throw Error("DUNGEON_MISMATCH");
}

// Entry gates describe persistent progression only. A cooldown or a reward
// still waiting for bag space temporarily closes the entry on the daily list.
Json condition(const Json& state, const Json& catalog, const Json& def) {
    const auto& encounter = catalog.at("combat").at("encounters").at(std::to_string(positive(def.at("encounterId"))));
    const auto level = std::max(def.value("minLevel", 1), encounter.value("minLevel", 1));
    if (positive(state.at("profile").at("level")) < level) return {{"cond_reason", 1}, {"param1", level}};
    if (def.contains("requiresStory")) {
        const auto story = positive(def.at("requiresStory"));
        if (!section(section(state, "stories"), std::to_string(story)).contains("completedAt"))
            return {{"cond_reason", 2}, {"param1", story}};
    }
    return Json::object();
}

struct Entry {
    std::int32_t dungeon;
    bool open;
    Json info;
};

Entry entry(const Json& state, const Json& catalog, std::int32_t dungeon, const Json& def, std::int64_t now) {
    const auto& record = section(section(state, "dungeons"), std::to_string(dungeon));
    auto open = condition(state, catalog, def).empty();
    try {
        domain::dungeons::eligible(state, dungeon, def, now);
    } catch (const Error& problem) {
        const string_view code = problem.what();
        if (code != "LEVEL_REQUIRED" && code != "STORY_REQUIRED" && code != "DUNGEON_CLAIM_REQUIRED" &&
            code != "DUNGEON_COOLDOWN" && code != "HISTORY_FULL") throw;
        open = false;
    }
    Json info{{"dungeon_id", dungeon}, {"is_passed", record.value("clears", 0) > 0}};
    const auto next = domain::number(record.value("availableAt", Json(0)), 0, 253402300799);
    if (next > now) {
        if (next > UINT32_MAX) throw Error("TIME_OUT_OF_RANGE");
        info["next_refresh_time"] = next;
    }
    return {dungeon, open, std::move(info)};
}

constexpr RoomRoute routes[] = {
    {"GetWorldMpInfoReq", "GetWorldMpInfoRsp", false},
    {"_DungeonQuickOpenReq", "_DungeonQuickOpenRsp", false},
    {"PlayerGetForceQuitBanInfoReq", "PlayerGetForceQuitBanInfoRsp", false},
    {"DungeonPlayerDieReq", "DungeonPlayerDieRsp", true},
    {"PlayerApplyEnterMpReq", "PlayerApplyEnterMpRsp", true},
    {"PlayerApplyEnterMpResultReq", "PlayerApplyEnterMpResultRsp", true},
    {"PlayerStartMatchReq", "PlayerStartMatchRsp", false},
    {"PlayerCancelMatchReq", "PlayerCancelMatchRsp", true},
    {"PlayerConfirmMatchReq", "PlayerConfirmMatchRsp", true},
    {"PlayerGuestConfirmMatchReq", "PlayerGuestConfirmMatchRsp", true},
    {"ChangeMpTeamAvatarReq", "ChangeMpTeamAvatarRsp", true},
    {"PlayerEnterDungeonReq", "PlayerEnterDungeonRsp", true},
    {"StartCoopPointReq", "StartCoopPointRsp", true},
    {"DungeonWayPointActivateReq", "DungeonWayPointActivateRsp", true},
    {"DungeonSlipRevivePointActivateReq", "DungeonSlipRevivePointActivateRsp", true},
    {"DungeonDieOptionReq", "DungeonDieOptionRsp", true},
    {"DungeonRestartReq", "DungeonRestartRsp", true},
    {"PlayerQuitDungeonReq", "PlayerQuitDungeonRsp", true},
    {"BackMyWorldReq", "BackMyWorldRsp", true},
    {"SceneKickPlayerReq", "SceneKickPlayerRsp", true},
    {"PlayerChatReq", "PlayerChatRsp", true},
};

void require_match(const Json& input) {
    if (input.value("match_type", "") != "MatchType_DUNGEON") throw Error("INVALID_MATCH_TYPE");
}
} // namespace

Json handlers::dungeon_entry(Context& ctx) {
    const auto& in = ctx.in;
    const auto& catalog = ctx.players.catalog();
    const auto& state = ctx.read();
    if (ctx.request == "GetDungeonEntryExploreConditionReq") {
        fields(in, {"dungeon_entry_config_id"}, {"scene_id", "point_id"});
        const auto dungeon = id(in, "dungeon_entry_config_id");
        const auto& def = definition(catalog, dungeon);
        auto [scene, point] = location(dungeon, def);
        same(in, "scene_id", scene);
        same(in, "point_id", point);
        return {{"dungeon_entry_cond", condition(state, catalog, def)}};
    }
    const bool daily = ctx.request == "GetDailyDungeonEntryInfoReq";
    if (daily) fields(in, {}, {"scene_id"});
    else fields(in, {}, {"scene_id", "point_id", "is_from_map", "scene_point_id_list"});
    const auto scene = in.contains("scene_id") ? id(in, "scene_id") : 0;
    const auto point = in.contains("point_id") ? id(in, "point_id") : 0;
    std::set<Point> requested;
    if (in.contains("scene_point_id_list")) {
        if (point || scene) throw Error("AMBIGUOUS_DUNGEON_QUERY");
        for (const auto& pair : batch(in, "scene_point_id_list"))
            if (!requested.emplace(id(pair, "key"), id(pair, "value")).second) throw Error("DUPLICATE_ID");
    }
    std::map<Point, std::vector<Entry>> groups;
    const auto now = ctx.now();
    for (const auto& [key, def] : catalog.at("dungeons").items()) {
        const auto dungeon = identifier(key);
        auto where = location(dungeon, def);
        if ((scene && scene != where.first) || (point && point != where.second) ||
            (!requested.empty() && !requested.contains(where))) continue;
        groups[where].push_back(entry(state, catalog, dungeon, def, now));
    }
    if (requested.size() > groups.size() || (point && groups.empty())) throw Error("UNKNOWN_DUNGEON_ENTRY");
    auto result = Json::object();
    if (!daily) {
        result["point_id"] = point;
        result["is_from_map"] = in.value("is_from_map", false);
    }
    for (auto& [where, entries] : groups) {
        std::ranges::sort(entries, {}, &Entry::dungeon);
        Json group{{"scene_id", where.first}, {"point_id", where.second}};
        for (const auto& item : entries) {
            if (daily) {
                Json daily_entry{{"dungeon_entry_id", where.second}, {"dungeon_entry_config_id", item.dungeon},
                                 {"dungeon_id_list", Json::array({item.dungeon})}, {"is_open", item.open}};
                if (item.open) {
                    daily_entry["recommend_dungeon_id"] = item.dungeon;
                    daily_entry["recommend_dungeon_entry_info"] = item.info;
                }
                result["daily_dungeon_info_list"].push_back(std::move(daily_entry));
                continue;
            }
            group["dungeon_entry_list"].push_back(item.info);
            result["dungeon_entry_list"].push_back(item.info);
            if (item.open) {
                if (!group.contains("recommend_dungeon_id")) group["recommend_dungeon_id"] = item.dungeon;
                if (!result.contains("recommend_dungeon_id")) result["recommend_dungeon_id"] = item.dungeon;
            }
        }
        if (!daily) result["dungeon_entry_point_list"].push_back(std::move(group));
    }
    return result;
}

std::span<const RoomRoute> room_routes() { return routes; }

Reply dispatch_room(const Registry& registry, domain::Players& players, domain::Rooms& rooms,
                    const RoomRoute& route, std::int32_t uid, const Json& in,
                    std::optional<std::int64_t> revision, std::string header) {
    const auto name = route.request;
    if (route.needs_revision && !revision) throw Error("REVISION_REQUIRED");
    if (name == "PlayerApplyEnterMpReq") {
        fields(in, {"target_uid"});
        const auto target = id(in, "target_uid");
        // The guest has no seat. Compare the host's public lobby revision instead.
        Frame frame{registry.id(route.response).value(), std::move(header), registry.encode(route.response, in)};
        return {std::move(frame), rooms.apply(uid, target, revision.value())};
    }
    const auto room = rooms.current(uid);
    if (route.needs_revision) {
        if (room.is_null()) throw Error("NOT_IN_ROOM");
        if (room.at("version") != *revision) throw storage::Conflict("Stale room version");
    }
    Json args = Json::object();
    Json reply = Json::object();
    string_view action;
    if (name == "GetWorldMpInfoReq") {
        fields(in, {});
        reply["is_in_mp_mode"] = !room.is_null() && room.at("members").size() > 1;
    } else if (name == "_DungeonQuickOpenReq") {
        fields(in, {"dungeon_entry_config_id"});
        const auto dungeon = id(in, "dungeon_entry_config_id");
        if (!room.is_null()) throw Error("ALREADY_IN_ROOM");
        action = "quickOpen";
        args = {{"dungeonId", dungeon}};
        reply = {{"dungeon_entry_config_id", dungeon}};
    } else if (name == "PlayerGetForceQuitBanInfoReq") {
        fields(in, {});
        if (const auto penalty = rooms.cooldown(uid)) {
            if (penalty->expires > UINT32_MAX) throw Error("TIME_OUT_OF_RANGE");
            reply = {{"match_id", penalty->dungeon}, {"expire_time", penalty->expires}};
        }
    } else if (name == "PlayerStartMatchReq") {
        fields(in, {"match_type", "dungeon_id"}, {"match_id"});
        require_match(in);
        const auto dungeon = id(in, "dungeon_id");
        same(in, "match_id", dungeon);
        if (!room.is_null()) throw Error("ALREADY_IN_ROOM");
        auto owner = players.get(uid);
        const auto& world = section(owner.state, "world");
        if (!world.contains("activeAvatarId")) throw Error("AVATAR_NOT_OWNED");
        action = "match";
        args = {{"dungeonId", dungeon}, {"avatarId", positive(world.at("activeAvatarId"))}};
        reply = {{"match_id", dungeon}, {"match_type", 1}, {"dungeon_id", dungeon}};
    } else {
        const auto dungeon = positive(room.at("dungeonId"));
        const bool host = room.at("hostUid") == uid;
        if (name == "PlayerApplyEnterMpResultReq") {
            fields(in, {"apply_uid"}, {"is_agreed"});
            action = "respond";
            // Proto3 omits false. An absent decision can never create an invitation.
            args = {{"uid", id(in, "apply_uid")}, {"accept", in.value("is_agreed", false)}};
            reply = in;
        } else if (name == "PlayerCancelMatchReq") {
            fields(in, {"match_type"});
            require_match(in);
            if (room.at("phase") != "lobby") throw Error("INVALID_ROOM_PHASE");
            action = "leave";
            reply = {{"match_type", 1}};
        } else if (name == "PlayerConfirmMatchReq" || name == "PlayerGuestConfirmMatchReq") {
            fields(in, {"match_type"}, {"is_agreed"});
            require_match(in);
            if ((name == "PlayerConfirmMatchReq") != host) throw Error("MATCH_ROLE_MISMATCH");
            action = "ready";
            const auto agreed = in.value("is_agreed", false);
            args = {{"ready", agreed}};
            reply = {{"match_type", 1}, {"match_id", dungeon}, {"is_agreed", agreed}};
        } else if (name == "ChangeMpTeamAvatarReq") {
            fields(in, {"cur_avatar_guid", "avatar_guid_list"});
            const auto& list = batch(in, "avatar_guid_list");
            if (list.size() != 1 || list.front() != in.at("cur_avatar_guid")) throw Error("INVALID_ROOM_TEAM");
            action = "ready";
            args = {{"ready", false}, {"avatarId", identifier(list.front().get_ref<const std::string&>())}};
            reply = in;
        } else if (name == "PlayerEnterDungeonReq" || name == "DungeonRestartReq") {
            const auto point = location(dungeon, definition(players.catalog(), dungeon)).second;
            if (name == "PlayerEnterDungeonReq") {
                fields(in, {"dungeon_id"}, {"point_id"});
                same(in, "dungeon_id", dungeon);
                same(in, "point_id", point);
                action = "start";
            } else {
                fields(in, {});
                action = "restart";
            }
            reply = {{"point_id", point}, {"dungeon_id", dungeon}};
        } else if (name == "StartCoopPointReq") {
            fields(in, {"coop_point"});
            const auto point = id(in, "coop_point");
            action = "startCoop";
            args = {{"pointId", point}};
            reply = {{"coop_point", point}, {"is_start", true},
                     {"start_main_coop", {{"id", dungeon}, {"status", 1}}}};
        } else if (name == "DungeonWayPointActivateReq") {
            fields(in, {"way_point_id"});
            action = "relay";
            args = {{"pointId", id(in, "way_point_id")}};
            reply = in;
        } else if (name == "DungeonSlipRevivePointActivateReq") {
            fields(in, {"slip_revive_point_id"});
            action = "bindRevive";
            args = {{"pointId", id(in, "slip_revive_point_id")}};
            reply = in;
        } else if (name == "DungeonPlayerDieReq") {
            fields(in, {"dungeon_id"}, {"die_type"});
            same(in, "dungeon_id", dungeon);
            if (in.contains("die_type") && in.at("die_type") != "PlayerDieType_PLAYER_DIE_KILL_BY_MONSTER")
                throw Error("INVALID_DEFEAT_TYPE");
            action = "callRescue";
        } else if (name == "DungeonDieOptionReq") {
            fields(in, {"die_option"}, {"is_quit_immediately"});
            if (in.at("die_option") != "PlayerDieOption_DIE_OPT_REVIVE" || in.value("is_quit_immediately", false))
                throw Error("INVALID_DIE_OPTION");
            action = "revive";
            // Encode before commit. The same revision is required by execute,
            // which checks the server-side HP, binding, budget and deadline.
            for (const auto& member : room.at("members")) {
                if (member.at("uid") != uid) continue;
                const auto left = domain::number(member.value("revivesLeft", Json(0)), 0, 3);
                reply = {{"die_option", in.at("die_option")}, {"revive_count", left ? left - 1 : 0}};
                break;
            }
        } else if (name == "PlayerQuitDungeonReq") {
            fields(in, {}, {"point_id", "is_quit_immediately"});
            const auto point = location(dungeon, definition(players.catalog(), dungeon)).second;
            same(in, "point_id", point);
            action = "leave";
            reply = {{"point_id", point}};
        } else if (name == "BackMyWorldReq") {
            fields(in, {});
            action = "leave";
        } else if (name == "SceneKickPlayerReq") {
            fields(in, {"target_uid"});
            action = "kick";
            args = {{"uid", id(in, "target_uid")}};
            reply = {{"target_uid", in.at("target_uid")}};
        } else if (name == "PlayerChatReq") {
            fields(in, {"chat_info"}, {"channel_id"});
            if (in.contains("channel_id") && in.at("channel_id") != room.at("id")) throw Error("ROOM_MISMATCH");
            const auto& chat = in.at("chat_info");
            fields(chat, {"text"}, {"uid"});
            if (chat.contains("uid") && chat.at("uid") != uid) throw Error("UID_MISMATCH");
            action = "chat";
            args = {{"text", chat.at("text")}};
        } else throw Error("UNSUPPORTED_PACKET");
    }
    Frame frame{registry.id(route.response).value(), std::move(header), registry.encode(route.response, reply)};
    if (action.empty()) {
        if (room.is_null()) return {std::move(frame), {}};
        return {std::move(frame), domain::number(room.at("version"), 1, INT64_MAX)};
    }
    Json command{{"action", action}, {"args", std::move(args)}};
    if (route.needs_revision) {
        command["version"] = *revision;
        command["roomId"] = room.at("id");
    }
    auto result = rooms.execute(uid, command);
    if (result.at("room").is_null()) return {std::move(frame), {}};
    return {std::move(frame), domain::number(result.at("room").at("version"), 1, INT64_MAX)};
}
} // namespace io::xiaohua::protocol
