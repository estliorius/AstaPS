#include "private_directory.hpp"
#include <io/xiaohua/domain/rooms.hpp>
#include <io/xiaohua/social/service.hpp>

#include <sqlite3.h>
#include <barrier>
#include <future>
#include <iostream>
#include <random>
#include <source_location>

namespace {
namespace fs = std::filesystem;
using namespace io::xiaohua;
using domain::Json;

void require(bool ok, std::source_location line = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Room test failed at line " + std::to_string(line.line()));
}

template<class E, class F>
void reject(F&& f, std::string_view reason = {}, std::source_location line = std::source_location::current()) {
    try {
        f();
    } catch (const E& error) {
        if (reason.empty() || reason == error.what()) return;
        throw std::runtime_error("Unexpected rejection at line " + std::to_string(line.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(line.line()));
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-rooms-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

const Json rules = Json::parse(R"({
  "economy":{"slots":1},
  "combat":{"encounters":{"1":{"name":"sparring","turnLimit":8,
      "waves":[[{"name":"watchman","hp":32,"attack":3}]]}}},
  "dungeons":{"1":{"name":"two or more","encounterId":1,"minPlayers":2,"maxPlayers":4,
      "turnSeconds":10,"cooldownSeconds":20,"rewards":{"44":2},"firstRewards":{"44":1}}},
  "stories":{"1":{"title":"Bridge","start":1,"stages":{
      "1":{"type":"objective","text":"Cross","signal":"dungeon.clear","id":1,"target":1,"next":2},
      "2":{"type":"ending","text":"Done"}}}}
})");

Json command(const Json& room, std::string_view action, const Json& args = Json::object()) {
    Json cmd{{"action", action}, {"args", args}};
    if (action != "create") {
        cmd["roomId"] = room.at("id");
        cmd["version"] = room.at("version");
    }
    return cmd;
}

const Json create = command({}, "create", {{"dungeonId", 1}, {"avatarId", 7}});
const Json basic{{"skill", "basic"}};
const Json ready{{"ready", true}};
const Json avatar{{"avatarId", 7}};

void edit_backup(const fs::path& path, const char* sql) {
    sqlite3* db = nullptr;
    const auto name = path.u8string();
    const auto result = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db, SQLITE_OPEN_READWRITE, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> close(db, sqlite3_close_v2);
    require(result == SQLITE_OK);
    require(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
}

void run(const fs::path& root) {
    const auto path = root / "rooms.sqlite";
    storage::Repository db(path);
    domain::Players players(db, rules);
    std::int64_t now = 2000000000;
    auto clock = [&] { return now; };
    domain::Rooms rooms(players, clock);
    storage::RoomStore store(db);
    for (int uid : {41, 42, 43}) {
        db.create_account("player" + std::to_string(uid), "stopwatch-test", uid);
        players.administer(uid, "avatar.grant", avatar);
        players.execute(uid, "story.start", {{"storyId", 1}});
    }
    social::Service social(path);
    const Json full{{"items", {{"8", 1}}}};
    players.administer(42, "inventory.give", full);
    auto room = rooms.execute(41, create).at("room");
    auto act = [&](int uid, std::string_view what, const Json& args = Json::object()) {
        room = rooms.execute(uid, command(room, what, args)).at("room");
    };
    require(room.at("version") == 1 && !room.at("public").get<bool>());
    require(rooms.view(42).at("lobbies").empty());
    reject<domain::Error>([&] { rooms.execute(41, create); }, "ALREADY_IN_ROOM");
    reject<domain::Error>([&] { act(42, "join", avatar); }, "INVITATION_REQUIRED");
    reject<domain::Error>([&] { act(41, "start"); }, "DUNGEON_PARTY_SIZE");
    reject<domain::Error>([&] { act(42, "start"); }, "NOT_IN_ROOM");
    act(41, "invite", {{"uid", 42}});
    require(rooms.view(42).at("lobbies").at(0).at("invited") == true);
    reject<domain::Error>([&] { act(42, "join", {{"avatarId", 8}}); }, "AVATAR_NOT_OWNED");
    act(41, "chat", {{"text", "before join"}});
    act(42, "join", avatar);
    require(room.at("messages").empty());
    reject<domain::Error>([&] { act(42, "kick", {{"uid", 41}}); }, "HOST_REQUIRED");
    reject<domain::Error>([&] { act(41, "start"); }, "NOT_ALL_READY");
    const auto stale = command(room, "ready", ready);
    for (int i = 0; i < 3; ++i) act(41, "chat", {{"text", "hello"}});
    reject<domain::Error>([&] { act(41, "chat", {{"text", "wait"}}); }, "CHAT_RATE_LIMIT");
    reject<storage::Conflict>([&] { rooms.execute(41, stale); });
    now += 5;
    act(42, "chat", {{"text", "hi"}});
    social.execute(42, "friend.block", {{"targetUid", 41}});
    require(rooms.view(41).at("room").at("messages").size() == 3);
    social.execute(42, "friend.unblock", {{"targetUid", 41}});

    // A block that races a new invitation must invalidate it at commit time.
    auto draft = store.current(41, now).value();
    draft.state.at("invites").push_back(43);
    social.execute(42, "friend.block", {{"targetUid", 43}});
    reject<storage::Conflict>([&] { store.publish(draft, 41, now); });
    reject<domain::Error>([&] { act(41, "invite", {{"uid", 43}}); }, "ACCOUNT_UNAVAILABLE");
    social.execute(42, "friend.unblock", {{"targetUid", 43}});
    db.set_disabled(43, true);
    reject<storage::Conflict>([&] { store.publish(draft, 41, now); });
    db.set_disabled(43, false);
    act(41, "invite", {{"uid", 43}});
    require(rooms.view(42).at("room").at("invites").empty());
    require(rooms.view(43).at("lobbies").size() == 1);
    social.execute(43, "friend.block", {{"targetUid", 42}});
    require(rooms.view(43).at("lobbies").empty());
    reject<domain::Error>([&] { act(43, "join", avatar); }, "ACCOUNT_UNAVAILABLE");
    social.execute(43, "friend.unblock", {{"targetUid", 42}});
    act(41, "ready", ready);
    act(42, "ready", ready);
    reject<domain::Error>([&] { act(42, "start"); }, "HOST_REQUIRED");
    act(41, "start");
    require(room.at("turnUid") == 41 && room.at("attempt") == 1 && room.at("invites").empty());
    require(!room.contains("definition") && !room.at("fight").contains("waves"));
    reject<domain::Error>([&] { act(42, "turn", basic); }, "TURN_REQUIRED");
    reject<domain::Error>([&] { act(41, "turn", {{"skill", "basic"}, {"actorUid", 42}}); });
    reject<domain::Error>([&] { act(41, "skip"); }, "TURN_NOT_EXPIRED");
    reject<domain::Error>([&] { act(41, "kick", {{"uid", 42}}); }, "INVALID_ROOM_PHASE");
    act(41, "turn", basic);
    require(room.at("turnUid") == 42);
    // Force a stale write on the second participant. The first player and
    // room revision have already been written when SQLite rolls back.
    storage::Repository other(path, storage::Repository::Open::existing);
    domain::Players peers(other, rules);
    domain::Rooms node(peers, clock);
    require(node.view(42).at("room") == room);
    auto group = std::vector{players.get(41), players.get(42)};
    group[0].state["profile"]["signature"] = "Invisible";
    auto durable = store.current(42, now).value();
    peers.administer(42, "avatar.grant", {{"avatarId", 8}});
    reject<storage::Conflict>([&] { store.publish(durable, 42, now, group, true); });
    require(node.view(42).at("room") == room);
    require(players.get(41).version == group[0].version && players.get(41).state.at("profile").at("signature") == "");

    const auto copy = root / "backup.sqlite";
    db.backup(copy);
    // A pre-approval backup has the same room/seat layout but no application table.
    edit_backup(copy, "DROP TABLE party_applications");
    storage::Repository::verify_backup(copy);
    const auto restored = root / "restore.sqlite";
    storage::Repository::restore(copy, restored);
    {
        storage::Repository replay(restored, storage::Repository::Open::existing);
        domain::Players restored_players(replay, rules);
        domain::Rooms resumed(restored_players, clock);
        require(resumed.view(42).at("room") == room && replay.healthy());
        resumed.execute(42, command(room, "chat", {{"text", "restored"}}));
        require(resumed.current(42).at("messages").back().at("text") == "restored");
    }
    edit_backup(copy, "DELETE FROM party_members WHERE uid=42");
    reject<std::runtime_error>([&] { storage::Repository::verify_backup(copy); });

    const auto before = std::vector{players.get(41), players.get(42)};
    const auto final_turn = command(room, "turn", basic);
    std::barrier gate(2);
    auto compete = [&](domain::Rooms& service) {
        gate.arrive_and_wait();
        try {
            return service.execute(42, final_turn).at("room").at("phase") == "cleared";
        } catch (const storage::Conflict&) {
            return false;
        }
    };
    auto winner = std::async(std::launch::async, compete, std::ref(rooms));
    const bool other_won = compete(node);
    require(winner.get() != other_won);
    room = rooms.view(41).at("room");
    require(room.at("phase") == "cleared" && !room.contains("turnUid"));
    reject<storage::Conflict>([&] { rooms.execute(42, final_turn); });
    for (const auto& entry : before) {
        auto settled = players.get(entry.uid);
        require(settled.version == entry.version + 1);
        require(settled.state.at("stories").at("1").at("completedAt") == now);
        require(settled.state.at("dungeons").at("1").at("clears") == 1);
    }
    require(players.get(41).state.at("inventory").at("44") == 3);
    require(players.get(42).state.at("dungeons").at("1").at("pendingRewards").at("44") == 3);
    act(41, "restart");
    reject<domain::Error>([&] { act(41, "ready", ready); }, "DUNGEON_COOLDOWN");
    reject<domain::Error>([&] { act(42, "ready", ready); }, "DUNGEON_CLAIM_REQUIRED");
    auto claim = [&] { players.execute(42, "dungeon.claim", {{"dungeonId", 1}}); };
    reject<domain::Error>(claim, "INVENTORY_FULL");
    players.execute(42, "inventory.discard", full);
    claim();
    require(players.get(42).state.at("inventory").at("44") == 3);
    reject<domain::Error>(claim, "REWARD_NOT_READY");
    now += 20;
    act(41, "ready", ready);
    act(42, "ready", ready);
    act(41, "start");
    now += 10;
    reject<domain::Error>([&] { act(41, "turn", basic); }, "TURN_EXPIRED");
    act(42, "skip");
    require(room.at("turnUid") == 42 && room.at("turnDeadline") == now + 10);
    act(41, "leave");
    require(room.is_null());
    room = rooms.view(42).at("room");
    require(room.at("phase") == "abandoned" && room.at("hostUid") == 42);
    require(players.get(42).state.at("dungeons").at("1").at("clears") == 1);
    act(42, "restart");
    auto old = room;
    act(42, "leave");
    require(!store.current(42, now));
    reject<domain::Error>([&] { rooms.execute(42, command(old, "leave")); }, "ROOM_EXPIRED");

    // Two independent game nodes may race to seat the same user.
    auto race_create = [&](domain::Rooms& service) {
        gate.arrive_and_wait();
        try {
            service.execute(43, create);
            return true;
        } catch (const storage::Conflict&) {
            return false;
        } catch (const domain::Error& e) {
            require(std::string_view(e.what()) == "ALREADY_IN_ROOM");
            return false;
        }
    };
    auto first = std::async(std::launch::async, race_create, std::ref(node));
    const bool second = race_create(rooms);
    require(first.get() != second);
    room = rooms.view(43).at("room");
    --now;
    reject<domain::Error>([&] { act(43, "ready", ready); }, "CLOCK_ROLLBACK");
    now = room.at("expiresAt").get<std::int64_t>();
    require(!store.current(43, now));
    reject<domain::Error>([&] { act(43, "ready", ready); }, "ROOM_EXPIRED");
    rooms.purge();
    require(!store.current(43, now - 1) && db.healthy());

    // Simultaneous automatic matching must produce one public party. Blocked
    // players receive their own room; retired room revisions are never reused.
    const Json match{{"action", "match"}, {"args", {{"avatarId", 7}, {"dungeonId", 1}}}};
    auto arrive = [&](domain::Rooms& service, int uid) {
        gate.arrive_and_wait();
        return service.execute(uid, match).at("room");
    };
    auto one = std::async(std::launch::async, arrive, std::ref(node), 41);
    auto two = arrive(rooms, 42);
    auto lobby = one.get();
    require(lobby.at("id") == two.at("id") && lobby.at("version") != two.at("version"));
    require(lobby.at("version") > room.at("version"));
    require(rooms.current(41).at("members").size() == 2 && rooms.current(42).at("public") == true);
    reject<domain::Error>([&] { rooms.execute(41, match); }, "ALREADY_IN_ROOM");
    social.execute(43, "friend.block", {{"targetUid", 42}});
    auto separate = rooms.execute(43, match).at("room");
    require(separate.at("id") != two.at("id") && separate.at("members").size() == 1);
    require(separate.at("version") > two.at("version"));
    rooms.execute(43, command(separate, "leave"));
    social.execute(43, "friend.unblock", {{"targetUid", 42}});
    auto merged = node.execute(43, match).at("room");
    require(merged.at("id") == two.at("id") && merged.at("members").size() == 3);
    require(merged.at("version") > separate.at("version") && db.healthy());

    now = merged.at("expiresAt").get<std::int64_t>();
    rooms.purge();
    const Json approval = command({}, "create",
        {{"dungeonId", 1}, {"avatarId", 7}, {"public", true}, {"approval", true}});
    const Json host{{"targetUid", 41}}, accept{{"uid", 42}, {"accept", true}};
    auto invalid = approval;
    invalid["args"]["public"] = false;
    reject<domain::Error>([&] { rooms.execute(41, invalid); }, "APPROVAL_REQUIRED");
    room = rooms.execute(41, approval).at("room");
    require(room.at("applications").empty());
    auto skipped = node.execute(42, match).at("room");
    require(skipped.at("id") != room.at("id"));
    reject<domain::Error>([&] { act(42, "apply", host); }, "ALREADY_IN_ROOM");
    node.execute(42, command(skipped, "leave"));
    reject<domain::Error>([&] { act(42, "join", avatar); }, "INVITATION_REQUIRED");
    reject<domain::Error>([&] { act(42, "apply", {{"targetUid", 43}}); }, "APPROVAL_REQUIRED");
    act(41, "chat", {{"text", "host only"}});
    const auto expires = room.at("expiresAt");
    const auto apply = command(room, "apply", host);
    now += 5;
    const auto submitted = node.execute(42, apply);
    require(submitted.at("room").is_null() && submitted.at("lobbies").front().at("applied") == true);
    require(!submitted.at("lobbies").front().contains("messages"));
    require(!submitted.at("lobbies").front().contains("members"));
    require(rooms.view(43).at("lobbies").front().at("applied") == false);
    require(!rooms.view(43).at("lobbies").front().contains("applications"));
    room = rooms.current(41);
    require(room.at("version") == submitted.at("applicationVersion") && room.at("expiresAt") == expires);
    require(room.at("applications").front() == Json{{"uid", 42}, {"expiresAt", now + 90}});
    reject<storage::Conflict>([&] { rooms.execute(42, apply); });
    reject<domain::Error>([&] { act(42, "apply", host); }, "APPLICATION_PENDING");
    reject<domain::Error>([&] { act(43, "withdraw"); }, "APPLICATION_NOT_FOUND");
    reject<domain::Error>([&] { act(41, "respond", {{"uid", 42}}); }, "MISSING_FIELD");
    reject<domain::Error>([&] { act(41, "respond", {{"uid", 42}, {"accept", 1}}); }, "INVALID_FIELDS");
    const auto stale_response = command(room, "respond", accept);
    const auto withdrawn = node.execute(42, command(room, "withdraw"));
    require(withdrawn.at("lobbies").front().at("applied") == false);
    reject<storage::Conflict>([&] { rooms.execute(41, stale_response); });
    room = rooms.current(41);
    require(room.at("applications").empty() && room.at("expiresAt") == expires);
    reject<domain::Error>([&] { act(42, "apply", host); }, "APPLICATION_COOLDOWN");
    now += 15;
    node.execute(42, command(room, "apply", host));
    room = rooms.current(41);
    db.set_disabled(42, true);
    require(rooms.current(41).at("applications").empty());
    reject<domain::Error>([&] { act(41, "respond", accept); }, "APPLICATION_NOT_FOUND");
    db.set_disabled(42, false);
    social.execute(42, "friend.block", host);
    require(rooms.current(41).at("applications").empty() && rooms.view(42).at("lobbies").empty());
    reject<domain::Error>([&] { act(41, "respond", accept); }, "APPLICATION_NOT_FOUND");
    auto pending = store.current(41, now).value();
    pending.state.at("invites").push_back(42);
    reject<storage::Conflict>([&] { store.publish(pending, 41, now, {}, false, 0, 42); });
    social.execute(42, "friend.unblock", host);
    now += 90;
    require(node.current(41).at("applications").empty());
    reject<domain::Error>([&] { act(41, "respond", accept); }, "APPLICATION_NOT_FOUND");
    node.execute(42, command(room, "apply", host));
    room = rooms.current(41);
    act(41, "respond", {{"uid", 42}, {"accept", false}});
    require(room.at("invites").empty());
    reject<domain::Error>([&] { act(42, "apply", host); }, "APPLICATION_COOLDOWN");
    now += 15;
    node.execute(42, command(room, "apply", host));
    room = rooms.current(41);
    act(41, "respond", accept);
    require(room.at("applications").empty() && room.at("invites") == Json::array({42}));
    require(rooms.current(42).is_null() && rooms.view(42).at("lobbies").front().at("invited") == true);
    reject<domain::Error>([&] { act(43, "join", avatar); }, "INVITATION_REQUIRED");
    act(42, "join", avatar);
    require(room.at("messages").empty());
    node.execute(43, command(room, "apply", host));
    room = rooms.current(41);
    require(!node.current(42).contains("applications"));
    reject<domain::Error>([&] { act(42, "respond", {{"uid", 43}, {"accept", true}}); }, "HOST_REQUIRED");
    require(room.at("applications").size() == 1 && db.healthy());
    act(41, "leave");
    room = node.current(42);
    require(room.at("applications").empty() && room.at("hostUid") == 42);
    const Json next_host{{"targetUid", 42}};
    node.execute(43, command(room, "apply", next_host));
    const auto elsewhere = rooms.execute(43, match).at("room");
    require(elsewhere.at("id") != room.at("id") && rooms.current(42).at("applications").empty());
    rooms.execute(43, command(elsewhere, "leave"));
    room = rooms.current(42);
    reject<domain::Error>([&] { act(42, "respond", {{"uid", 43}, {"accept", true}}); }, "APPLICATION_NOT_FOUND");
    rooms.execute(43, command(room, "apply", next_host));
    room = rooms.current(42);
    const auto review_copy = root / "review.sqlite";
    db.backup(review_copy);
    storage::Repository::verify_backup(review_copy);
    {
        storage::Repository recovered(review_copy, storage::Repository::Open::existing);
        domain::Players restored_players(recovered, rules);
        domain::Rooms resumed(restored_players, clock);
        require(resumed.current(42) == room && resumed.view(43).at("lobbies").front().at("applied") == true);
    }
    edit_backup(review_copy, "DROP TABLE party_applications");
    reject<std::runtime_error>([&] { storage::Repository::verify_backup(review_copy); });

    // Race approval against withdrawal on different game nodes. Neither can force a seat.
    auto change = [&](domain::Rooms& service, int actor, Json cmd) {
        gate.arrive_and_wait();
        try {
            service.execute(actor, cmd);
            return true;
        } catch (const storage::Conflict&) {
            return false;
        } catch (const domain::Error& error) {
            require(std::string_view(error.what()) == "APPLICATION_NOT_FOUND");
            return false;
        }
    };
    auto retract = std::async(std::launch::async, change, std::ref(node), 43, command(room, "withdraw"));
    const bool approved = change(rooms, 42, command(room, "respond", {{"uid", 43}, {"accept", true}}));
    require(approved != retract.get());
    require(rooms.current(42).at("applications").empty() && rooms.current(43).is_null());
    require(node.view(43).at("lobbies").front().at("invited") == approved);
    require(db.healthy());
}
} // namespace

int main() {
    try {
        Temporary temporary;
        run(temporary.root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
