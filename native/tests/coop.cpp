#include "../src/protocol/coop.hpp"

#include <iostream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;
using Revision = std::optional<std::int64_t>;
const Json empty = Json::object();

void require(bool truth, std::source_location source = std::source_location::current()) {
    if (!truth) throw std::runtime_error("Co-op packet assertion at line " + std::to_string(source.line()));
}

const Json rules = Json::parse(R"({
  "world":{"scenes":{"3":{"points":{"9":{"position":[1,2,3]}}}}},
  "combat":{"encounters":{
    "1":{"name":"drill","turnLimit":4,"waves":[[{"name":"sample","hp":32,"attack":2}]]},
    "2":{"name":"relay","turnLimit":4,"waves":[[{"name":"watch","hp":32,"attack":5000}]]}
  }},
  "dungeons":{
    "1":{"name":"ladder","sceneId":3,"pointId":9,"encounterId":1,"minPlayers":2,"maxPlayers":4,"turnSeconds":10,
         "coop":{"pointId":401,"required":2,"rescues":1,"hpPercent":50,"rewards":{"44":2}}},
    "2":{"name":"hill","sceneId":3,"pointId":9,"encounterId":1,"minLevel":2,"minPlayers":1,"maxPlayers":2,"turnSeconds":10},
    "3":{"name":"bridge","encounterId":1,"requiresStory":7,"minPlayers":1,"maxPlayers":2,"turnSeconds":10},
    "4":{"name":"bank","encounterId":1,"minPlayers":1,"maxPlayers":4,"turnSeconds":10,
         "revive":{"pointId":301,"perPlayer":2,"hpPercent":60},
         "nextStages":[{"encounterId":2,"revivePointId":302,"relayPointId":303}]}
  },
  "stories":{"7":{"title":"Prerequisite","start":1,"stages":{
    "1":{"type":"objective","text":"Attack","signal":"combat.win","id":1,"target":1,"next":2},
    "2":{"type":"ending","text":"Done"}}}}
})");

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules};
    domain::Rooms rooms{players};
    protocol::Dispatcher dispatcher{registry, players, nullptr, nullptr, &rooms};
    std::set<string_view> exercised;

    Fixture() {
        for (auto uid : {41, 42}) {
            db.create_account("joined-" + std::to_string(uid), "test password", uid);
            players.administer(uid, "avatar.grant", {{"avatarId", 7}});
        }
        players.administer(42, "avatar.grant", {{"avatarId", 8}});
    }

    protocol::Reply execute(int uid, string_view name, const Json& input, Revision version) const {
        auto opcode = registry.id(name).value();
        auto head = registry.encode("PacketHead", {{"client_sequence_id", 7}});
        return dispatcher.dispatch(uid, {opcode, head, registry.encode(name, input)}, version);
    }

    void denied(int uid, string_view name, const Json& input, Revision rev, string_view reason,
                std::source_location line = std::source_location::current()) const {
        const auto before = rooms.current(uid);
        const auto record = players.get(uid);
        try {
            execute(uid, name, input, rev);
        } catch (const storage::Conflict&) {
            require(reason == "CONFLICT", line);
            require(before == rooms.current(uid), line);
            return;
        } catch (const domain::Error& error) {
            if (error.what() != reason)
                throw std::runtime_error("Unexpected error at line " + std::to_string(line.line()) + ": " + error.what());
            require(before == rooms.current(uid) && record.version == players.get(uid).version, line);
            return;
        }
        throw std::runtime_error("Expected rejection at line " + std::to_string(line.line()));
    }

    Revision version(int uid) const {
        const auto seat = rooms.current(uid);
        if (seat.is_null()) return {};
        return seat.at("version").get<std::int64_t>();
    }

    Json send(int uid, string_view name, const Json& input = empty, bool guarded = true, bool player = false) {
        auto expected = guarded ? version(uid) : Revision{};
        if (guarded) denied(uid, name, input, {}, "REVISION_REQUIRED");
        auto reply = execute(uid, name, input, expected);
        const auto response = std::string(name.substr(0, name.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode).value() == response);
        require(registry.decode("PacketHead", reply.frame.header).at("client_sequence_id") == 7);
        require(reply.revision == (player ? Revision(players.get(uid).version) : version(uid)));
        exercised.insert(name);
        return registry.decode(response, reply.frame.body);
    }
};

void run() {
    Fixture f;
    const auto daily = f.send(41, "GetDailyDungeonEntryInfoReq", {{"scene_id", 3}}, false, true);
    require(daily.at("daily_dungeon_info_list").size() == 2);
    require(daily.at("daily_dungeon_info_list")[0].at("is_open") == true);
    require(!daily.at("daily_dungeon_info_list")[1].value("is_open", false));
    const auto point = f.send(41, "DungeonEntryInfoReq", {{"point_id", 9}, {"scene_id", 3}, {"is_from_map", true}},
                              false, true);
    require(point.at("dungeon_entry_list").size() == 2 && point.at("is_from_map") == true);
    require(point.at("dungeon_entry_point_list")[0].at("recommend_dungeon_id") == 1);
    const auto pairs = Json::array({{{"key", 3}, {"value", 9}}});
    require(f.send(41, "DungeonEntryInfoReq", {{"scene_point_id_list", pairs}}, false, true)
                .at("dungeon_entry_list").size() == 2);
    auto gate = [&](int dungeon) {
        return f.send(41, "GetDungeonEntryExploreConditionReq", {{"dungeon_entry_config_id", dungeon}}, false, true)
            .at("dungeon_entry_cond");
    };
    require(gate(1).empty() && gate(2).at("param1") == 2 && gate(3).at("param1") == 7);
    f.denied(41, "DungeonEntryInfoReq", {{"point_id", 8}}, {}, "UNKNOWN_DUNGEON_ENTRY");
    f.denied(41, "GetDungeonEntryExploreConditionReq", {{"dungeon_entry_config_id", 1}, {"scene_id", 2}},
             {}, "DUNGEON_MISMATCH");
    require(!f.send(41, "GetWorldMpInfoReq", empty, false).value("is_in_mp_mode", false));

    constexpr auto quick = "_DungeonQuickOpenReq", restriction = "PlayerGetForceQuitBanInfoReq";
    require(f.send(41, restriction, empty, false).empty());
    f.denied(41, quick, {{"dungeon_entry_config_id", 1}}, {}, "DUNGEON_PARTY_SIZE");
    f.denied(41, quick, {{"dungeon_entry_config_id", 2}}, {}, "LEVEL_REQUIRED");
    f.denied(41, quick, {{"dungeon_entry_config_id", 3}}, {}, "STORY_REQUIRED");
    const Json quick_start{{"dungeon_entry_config_id", 4}};
    require(f.send(41, quick, quick_start, false) == quick_start);
    require(f.rooms.current(41).at("phase") == "active" && f.rooms.current(41).at("public") == false);
    f.denied(41, quick, quick_start, {}, "ALREADY_IN_ROOM");
    const Json request{{"dungeon_id", 4}, {"die_type", 1}};
    constexpr auto aid = "DungeonPlayerDieReq";
    f.denied(41, aid, request, f.version(41), "PLAYER_NOT_DOWN");
    f.send(41, "BackMyWorldReq");
    require(!f.version(41));
    const Json match{{"match_type", 1}, {"dungeon_id", 1}};
    const Json agreed{{"match_type", 1}, {"is_agreed", true}};
    const Json cancel{{"match_type", 1}};
    const Json enter{{"dungeon_id", 1}, {"point_id", 9}};
    auto start = [&](int uid) { return f.send(uid, "PlayerStartMatchReq", match, false); };
    f.denied(41, "PlayerStartMatchReq", {{"match_type", 2}, {"dungeon_id", 1}}, {}, "INVALID_MATCH_TYPE");
    f.denied(41, "PlayerStartMatchReq", {{"match_type", 1}, {"dungeon_id", 2}}, {}, "LEVEL_REQUIRED");
    require(start(41).at("match_id") == 1);
    const auto old = f.version(41);
    f.send(41, "PlayerCancelMatchReq", cancel);
    start(41);
    f.denied(41, "BackMyWorldReq", empty, old, "CONFLICT");
    start(42);
    require(f.send(42, "GetWorldMpInfoReq", empty, false).at("is_in_mp_mode") == true);
    f.denied(42, "PlayerConfirmMatchReq", agreed, f.version(42), "MATCH_ROLE_MISMATCH");
    f.denied(41, "PlayerGuestConfirmMatchReq", agreed, f.version(41), "MATCH_ROLE_MISMATCH");
    const Json team{{"cur_avatar_guid", "8"}, {"avatar_guid_list", Json::array({"8"})}};
    f.denied(41, "ChangeMpTeamAvatarReq", team, f.version(41), "AVATAR_NOT_OWNED");
    require(f.send(42, "ChangeMpTeamAvatarReq", team).at("cur_avatar_guid") == "8");
    f.denied(42, "PlayerChatReq", {{"chat_info", {{"uid", 41}, {"text", "forged"}}}}, f.version(42), "UID_MISMATCH");
    f.send(42, "PlayerChatReq", {{"chat_info", {{"uid", 42}, {"text", "ready"}}}});
    require(f.rooms.current(41).at("messages").front().at("text") == "ready");
    f.send(41, "PlayerConfirmMatchReq", agreed);
    f.denied(41, "PlayerEnterDungeonReq", enter, f.version(41), "NOT_ALL_READY");
    f.send(42, "PlayerGuestConfirmMatchReq", agreed);
    f.denied(42, "PlayerEnterDungeonReq", enter, f.version(42), "HOST_REQUIRED");
    require(f.send(41, "PlayerEnterDungeonReq", enter).at("point_id") == 9);
    constexpr auto cooperative = "StartCoopPointReq";
    const Json assigned{{"coop_point", 401}};
    const auto pending = f.version(42);
    f.denied(42, cooperative, empty, pending, "MISSING_FIELD");
    f.denied(42, cooperative, {{"coop_point", 402}}, pending, "COOP_POINT_MISMATCH");
    const auto coop = f.send(42, cooperative, assigned);
    require(coop.at("is_start") == true && coop.at("coop_point") == 401);
    require(coop.at("start_main_coop").at("id") == 1 && coop.at("start_main_coop").at("status") == "Status_RUNNING");
    f.denied(42, cooperative, assigned, pending, "CONFLICT");
    f.denied(41, cooperative, assigned, f.version(41), "COOP_ALREADY_STARTED");
    f.denied(41, "DungeonRestartReq", empty, f.version(41), "INVALID_ROOM_PHASE");
    f.denied(42, "PlayerCancelMatchReq", cancel, f.version(42), "INVALID_ROOM_PHASE");
    for (const auto uid : {41, 42}) {
        const auto room = f.rooms.current(uid);
        f.rooms.execute(uid, {{"action", "turn"}, {"roomId", room.at("id")}, {"version", room.at("version")},
                              {"args", {{"skill", "basic"}}}});
    }
    require(f.rooms.current(41).at("phase") == "cleared");
    for (const auto uid : {41, 42}) require(f.players.get(uid).state.at("inventory").at("44") == 2);
    require(f.send(41, "DungeonEntryInfoReq", {{"point_id", 9}}, false, true)
                .at("dungeon_entry_list").front().at("is_passed") == true);
    require(f.send(41, "DungeonRestartReq").at("dungeon_id") == 1);
    f.denied(42, "SceneKickPlayerReq", {{"target_uid", 41}}, f.version(42), "HOST_REQUIRED");
    f.send(41, "SceneKickPlayerReq", {{"target_uid", 42}});
    start(42);
    f.send(42, "PlayerQuitDungeonReq", {{"point_id", 9}});
    f.send(41, "BackMyWorldReq");
    require(f.rooms.current(41).is_null() && f.rooms.current(42).is_null() && f.db.healthy());

    constexpr auto apply = "PlayerApplyEnterMpReq", respond = "PlayerApplyEnterMpResultReq";
    const Json target{{"target_uid", 41}}, accept{{"apply_uid", 42}, {"is_agreed", true}};
    const Json review{{"action", "create"}, {"args", {{"public", true}, {"approval", true},
                                                       {"dungeonId", 1}, {"avatarId", 7}}}};
    f.rooms.execute(41, review);
    const auto version = f.version(41);
    f.denied(42, apply, target, {}, "REVISION_REQUIRED");
    f.denied(42, apply, target, old, "CONFLICT");
    f.denied(42, apply, empty, version, "MISSING_FIELD");
    f.denied(42, apply, {{"target_uid", 100}}, version, "APPROVAL_REQUIRED");
    f.denied(41, respond, accept, version, "APPLICATION_NOT_FOUND");
    const auto submission = f.execute(42, apply, target, version);
    require(submission.revision == f.version(41) && submission.revision != version && !f.version(42));
    const auto reply = protocol::Frame::parse(submission.frame.serialize());
    require(f.registry.name(reply.opcode) == "PlayerApplyEnterMpRsp");
    require(f.registry.decode("PlayerApplyEnterMpRsp", reply.body) == target);
    require(f.registry.decode("PacketHead", reply.header).at("client_sequence_id") == 7);
    f.exercised.insert(apply);
    f.denied(42, apply, target, f.version(41), "APPLICATION_PENDING");
    f.denied(41, respond, accept, version, "CONFLICT");
    f.denied(42, respond, accept, f.version(41), "NOT_IN_ROOM");
    require(f.send(41, respond, accept) == accept);
    require(!f.version(42) && f.rooms.current(41).at("members").size() == 1);
    require(f.rooms.view(42).at("lobbies").front().at("invited") == true);
    f.denied(41, respond, accept, f.version(41), "APPLICATION_NOT_FOUND");
    f.send(41, "BackMyWorldReq");
    f.rooms.execute(41, review);
    f.execute(42, apply, target, f.version(41));
    require(f.send(41, respond, {{"apply_uid", 42}}) == Json{{"apply_uid", 42}});
    require(f.rooms.current(41).at("invites").empty() && f.rooms.current(41).at("applications").empty());
    f.send(41, "BackMyWorldReq");

    constexpr auto relay = "DungeonWayPointActivateReq", bind = "DungeonSlipRevivePointActivateReq";
    constexpr auto revive = "DungeonDieOptionReq";
    const Json waypoint{{"way_point_id", 303}}, point2{{"slip_revive_point_id", 302}}, choice{{"die_option", 3}};
    f.rooms.execute(41, {{"action", "create"}, {"args", {{"dungeonId", 4}, {"avatarId", 7}}}});
    f.send(41, "PlayerConfirmMatchReq", agreed);
    f.send(41, "PlayerEnterDungeonReq", {{"dungeon_id", 4}});
    f.denied(41, cooperative, assigned, f.version(41), "COOP_UNAVAILABLE");
    f.denied(41, relay, waypoint, f.version(41), "RELAY_POINT_MISMATCH");
    f.denied(41, bind, point2, f.version(41), "REVIVE_POINT_MISMATCH");
    auto basic = [&]() {
        auto room = f.rooms.current(41);
        f.rooms.execute(41, {{"action", "turn"}, {"roomId", room.at("id")}, {"version", room.at("version")},
                              {"args", {{"skill", "basic"}}}});
    };
    basic();
    basic();
    require(f.rooms.current(41).at("stageIndex") == 2);
    f.denied(41, bind, point2, f.version(41), "RELAY_REQUIRED");
    f.denied(41, relay, empty, f.version(41), "MISSING_FIELD");
    require(f.send(41, relay, waypoint) == waypoint);
    f.denied(41, bind, empty, f.version(41), "MISSING_FIELD");
    require(f.send(41, bind, point2) == point2);
    f.denied(41, revive, choice, f.version(41), "PLAYER_NOT_DOWN");
    basic();
    require(f.rooms.current(41).at("phase") == "defeat");
    f.denied(41, aid, {{"dungeon_id", 1}}, f.version(41), "DUNGEON_MISMATCH");
    f.denied(41, aid, {{"dungeon_id", 4}, {"die_type", 6}}, f.version(41), "INVALID_DEFEAT_TYPE");
    const auto prior = f.rooms.current(41);
    f.send(41, aid, request);
    const auto alerted = f.rooms.current(41);
    require(alerted.at("fight") == prior.at("fight") && alerted.at("rescueUntil") == prior.at("rescueUntil"));
    require(alerted.at("members").front().contains("rescueRequestedAt"));
    f.denied(41, aid, request, f.version(41), "RESCUE_ALREADY_REQUESTED");
    auto down = f.version(41);
    f.denied(41, revive, empty, down, "MISSING_FIELD");
    f.denied(41, revive, {{"die_option", 1}}, down, "INVALID_DIE_OPTION");
    f.denied(41, revive, {{"die_option", 3}, {"is_quit_immediately", true}}, down, "INVALID_DIE_OPTION");
    const auto revived = f.send(41, revive, choice);
    require(!f.rooms.current(41).at("members").front().contains("rescueRequestedAt"));
    require(revived.at("revive_count") == 1 && revived.at("die_option") == "PlayerDieOption_DIE_OPT_REVIVE");
    require(f.rooms.current(41).at("phase") == "active");
    f.denied(41, revive, choice, down, "CONFLICT");
    f.denied(41, revive, choice, f.version(41), "PLAYER_NOT_DOWN");
    basic();
    require(f.rooms.current(41).at("phase") == "cleared");
    require(f.db.healthy());

    for (const auto& route : protocol::room_routes()) require(f.exercised.erase(route.request) == 1);
    for (auto name : protocol::handlers::entry_requests) require(f.exercised.erase(name) == 1);
    require(f.exercised.empty());
}
} // namespace

int main() {
    try {
        run();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
