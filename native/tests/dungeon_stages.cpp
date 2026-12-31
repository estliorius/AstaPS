#include "private_directory.hpp"
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/rooms.hpp>

#include <barrier>
#include <future>
#include <iostream>
#include <random>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
namespace fs = std::filesystem;

void require(bool ok, std::source_location line = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Dungeon stage assertion at line " + std::to_string(line.line()));
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-stages-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

const Json rules = Json::parse(R"({
  "combat":{"encounters":{
    "1":{"name":"start","turnLimit":5,"waves":[[{"name":"a","hp":1,"attack":5000}]]},
    "2":{"name":"end","turnLimit":6,"waves":[[{"name":"b","hp":32,"attack":5000}]],"rewards":{"99":5}}
  }},
  "dungeons":{"1":{"name":"two","encounterId":1,"minPlayers":1,"maxPlayers":4,"turnSeconds":10,
    "revive":{"pointId":301,"perPlayer":2,"hpPercent":60},
    "nextStages":[{"encounterId":2,"revivePointId":302,"relayPointId":303}],
    "rewards":{"44":2},"firstRewards":{"44":1}}}
})");
const Json empty = Json::object(), basic{{"skill", "basic"}}, guard{{"skill", "guard"}}, ready{{"ready", true}};
const Json first{{"pointId", 301}}, second{{"pointId", 302}}, relay{{"pointId", 303}};
const Json create{{"action", "create"}, {"args", {{"dungeonId", 1}, {"avatarId", 7}, {"public", true}}}};

void validation() {
    auto reject = [](const auto& edit, std::source_location source = std::source_location::current()) {
        auto config = rules;
        edit(config["dungeons"]["1"]);
        try {
            domain::Rules invalid(config);
        } catch (const domain::Error&) {
            return;
        }
        require(false, source);
    };
    reject([](Json& def) { def["revive"]["perPlayer"] = 4; });
    reject([](Json& def) { def["revive"]["hpPercent"] = 0; });
    reject([](Json& def) { def["nextStages"][0]["encounterId"] = 19; });
    reject([](Json& def) { def["nextStages"][0]["relayPointId"] = 301; });
    reject([](Json& def) { def["nextStages"][0].erase("revivePointId"); });
    reject([](Json& def) { def["nextStages"][0]["rewards"] = {{"44", 100}}; });
    reject([](Json& def) { def.erase("revive"); });
    reject([](Json& def) { def["nextStages"] = Json::array(); });
    reject([](Json& def) {
        def["nextStages"] = Json::array();
        for (int i = 0; i < 4; ++i)
            def["nextStages"].push_back({{"encounterId", 2}});
    });
    auto config = rules;
    config["combat"]["encounters"]["2"]["minLevel"] = 5;
    require(domain::Rules(config).catalog().at("dungeons").at("1").at("minLevel") == 5);
    config["combat"]["encounters"]["1"]["minLevel"] = 8;
    require(domain::Rules(config).catalog().at("dungeons").at("1").at("minLevel") == 8);
    config["combat"]["encounters"]["2"]["turnLimit"] = 196;
    try {
        domain::Rules invalid(config);
    } catch (const domain::Error& error) {
        require(std::string_view(error.what()) == "INVALID_DUNGEON_STAGES");
        return;
    }
    require(false);
}

Json command(const Json& room, std::string_view action, const Json& args = empty) {
    return {{"action", action}, {"args", args}, {"roomId", room.at("id")}, {"version", room.at("version")}};
}

void check_saved(storage::RoomStore& store, const Json& room, std::int64_t now) {
    require(!room.at("fight").contains("roomRulesVersion"));
    const auto saved = store.current(41, now).value();
    const auto& fight = saved.state.at("fight");
    require(fight.at("roomRulesVersion") == 2);
    if (room.at("phase") != "active") return;
    // A legacy worker submits the stored fight unmodified to the strict
    // combat validator, both for normal input and for timeout defense.
    for (const auto& input : {basic, guard}) {
        auto copy = fight;
        try {
            domain::combat::party_turn(copy, domain::positive(room.at("turnUid")), input, now);
        } catch (const domain::Error& error) {
            require(std::string_view(error.what()) == "INVALID_FIELDS" && copy == fight);
            continue;
        }
        require(false);
    }
}

void run(const fs::path& path) {
    std::int64_t now = 2000000000;
    auto clock = [&] { return now; };
    storage::Repository db(path);
    domain::Players players(db, rules);
    domain::Rooms rooms(players, clock);
    storage::RoomStore store(db);
    for (auto uid : {41, 42, 43}) {
        db.create_account("stage-" + std::to_string(uid), "local test password", uid);
        players.administer(uid, "avatar.grant", {{"avatarId", 7}});
    }
    players.administer(42, "avatar.grant", {{"avatarId", 8}});
    auto old = rules;
    old["dungeons"]["1"].erase("revive");
    old["dungeons"]["1"].erase("nextStages");
    old["combat"]["encounters"].erase("2");
    storage::Repository db2(path);
    domain::Players previous(db2, old);
    domain::Rooms node(previous, clock);

    // A pre-upgrade room has no stage metadata. A restart with the same ID
    // and a new definition must not add opponents or rescue rights mid-run.
    auto room = node.execute(43, create).at("room");
    node.execute(43, command(room, "ready", ready));
    room = node.execute(43, command(node.current(43), "start")).at("room");
    require(!room.contains("stageIndex") && !room.contains("revive"));
    require(!store.current(43, now)->state.at("fight").contains("roomRulesVersion"));
    auto act = [&](int uid, std::string_view action, const Json& args = empty) {
        room = rooms.execute(uid, command(room, action, args)).at("room");
    };
    auto deny = [&](int uid, std::string_view action, const Json& args, std::string_view expected,
                    std::source_location source = std::source_location::current()) {
        const auto before = rooms.current(uid);
        const auto version = players.get(uid).version;
        try {
            rooms.execute(uid, command(room, action, args));
        } catch (const domain::Error& error) {
            require(error.what() == expected, source);
            require(before == rooms.current(uid) && version == players.get(uid).version, source);
            return;
        }
        require(false, source);
    };
    deny(43, "bindRevive", first, "REVIVE_UNAVAILABLE");
    act(43, "turn", basic);
    require(room.at("phase") == "cleared" && players.get(43).state.at("dungeons").at("1").at("bestTurns") == 1);
    act(43, "leave");

    auto race = [&](int uid, std::string_view action, const Json& args) {
        const auto request = command(room, action, args);
        std::barrier gate(2);
        auto compete = [&](domain::Rooms& service) {
            gate.arrive_and_wait();
            try {
                service.execute(uid, request);
                return true;
            } catch (const storage::Conflict&) {
                return false;
            }
        };
        auto first_result = std::async(std::launch::async, compete, std::ref(rooms));
        const bool other = compete(node);
        require(first_result.get() != other);
        room = rooms.current(uid);
        require(node.current(uid) == room);
    };

    room = rooms.execute(41, create).at("room");
    auto start = [&] {
        act(41, "ready", ready);
        act(41, "start");
        require(room.at("stageIndex") == 1 && room.at("stageCount") == 2 && room.at("totalTurns") == 0);
        require(!room.contains("definition") && !room.at("fight").contains("waves"));
        check_saved(store, room, now);
    };
    start();
    const auto owner_version = players.get(41).version;
    deny(42, "bindRevive", first, "NOT_IN_ROOM");
    deny(41, "turn", {{"skill", "basic"}, {"stageIndex", 2}}, "INVALID_FIELDS");
    deny(41, "turn", {{"skill", "guard"}, {"hp", 0}}, "INVALID_FIELDS");
    deny(41, "revive", {{"uid", 42}}, "INVALID_FIELDS");
    deny(41, "bindRevive", second, "REVIVE_POINT_MISMATCH");
    act(41, "bindRevive", first);
    deny(41, "bindRevive", first, "REVIVE_ALREADY_BOUND");
    act(41, "turn", guard);
    require(room.at("phase") == "defeat" && room.at("rescueUntil") == now + 10 && !room.contains("turnUid"));
    check_saved(store, room, now);
    deny(41, "turn", basic, "INVALID_ROOM_PHASE");
    {
        const auto backup = path.parent_path() / "defeat.sqlite";
        db.backup(backup);
        storage::Repository::verify_backup(backup);
        const auto copy = path.parent_path() / "restored.sqlite";
        storage::Repository::restore(backup, copy);
        storage::Repository restored(copy, storage::Repository::Open::existing);
        domain::Players team(restored, old);
        domain::Rooms resumed(team, clock);
        storage::RoomStore recovered(restored);
        require(resumed.current(41) == room);
        check_saved(recovered, room, now);
        const auto joined = resumed.execute(41, command(room, "revive")).at("room");
        require(joined.at("members")[0].at("revivesLeft") == 1 && restored.healthy());
        check_saved(recovered, joined, now);
        // Deliberately edit only the isolated restored fixture. Neither an
        // unknown version nor an absent or mistyped marker is a legacy fight.
        for (const auto& version : {Json(3), Json(2.0), Json(nullptr)}) {
            auto invalid = recovered.current(41, now).value();
            auto& fight = invalid.state.at("fight");
            if (version.is_null()) fight.erase("roomRulesVersion");
            else fight["roomRulesVersion"] = version;
            recovered.publish(invalid, 41, now);
            auto request = command(joined, "turn", basic);
            request["version"] = invalid.version;
            try {
                resumed.execute(41, request);
            } catch (const domain::Error& error) {
                require(std::string_view(error.what()) == "UNSUPPORTED_ROOM_VERSION");
                require(recovered.current(41, now)->version == invalid.version && team.get(41).version == owner_version);
                continue;
            }
            require(false);
        }
    }
    now += 9;
    race(41, "revive", empty);
    check_saved(store, room, now);
    require(room.at("phase") == "active" && room.at("turnDeadline") == now + 10 && !room.contains("rescueUntil"));
    require(room.at("fight").at("members")[0].at("hp") == 60 && room.at("members")[0].at("revivesLeft") == 1);
    deny(41, "revive", empty, "PLAYER_NOT_DOWN");
    // This node has no definition of encounter 2. The saved route supplies it.
    room = node.execute(41, command(room, "turn", {{"skill", "flare"}})).at("room");
    check_saved(store, room, now);
    require(room.at("stageIndex") == 2 && room.at("totalTurns") == 2 && room.at("fight").at("turn") == 0);
    require(room.at("fight").at("members")[0].at("hp") == 100);
    require(room.at("fight").at("members")[0].at("cooldowns").at("flare") == 0);
    require(room.at("members")[0].at("reviveBound") == false && room.at("members")[0].at("revivesLeft") == 1);
    require(players.get(41).version == owner_version);
    deny(41, "bindRevive", second, "RELAY_REQUIRED");
    act(41, "relay", relay);
    deny(41, "relay", relay, "RELAY_ALREADY_ACTIVE");
    act(41, "bindRevive", second);
    act(41, "turn", basic);
    act(41, "revive");
    require(room.at("members")[0].at("revivesLeft") == 0);
    race(41, "turn", basic);
    require(room.at("phase") == "cleared" && room.at("totalTurns") == 4);
    auto owner = players.get(41);
    require(owner.version == owner_version + 1 && owner.state.at("inventory").at("44") == 3);
    require(!owner.state.at("inventory").contains("99") && owner.state.at("dungeons").at("1").at("bestTurns") == 4);
    deny(41, "turn", basic, "INVALID_ROOM_PHASE");
    act(41, "restart");
    require(!room.contains("stageIndex") && !room.contains("revive") && !room.at("members")[0].contains("revivesLeft"));

    start();
    act(41, "bindRevive", first);
    act(41, "turn", guard);
    now += 10;
    act(41, "chat", {{"text", "expired"}});
    deny(41, "revive", empty, "RESCUE_EXPIRED");
    act(41, "restart");
    require(!room.contains("rescueUntil"));
    start();
    act(41, "bindRevive", first);
    for (int i = 0; i < 2; ++i) {
        act(41, "turn", guard);
        act(41, "revive");
    }
    act(41, "turn", guard);
    require(room.at("phase") == "defeat" && !room.contains("rescueUntil"));
    deny(41, "revive", empty, "INVALID_ROOM_PHASE");
    act(41, "restart");
    start();
    act(41, "turn", guard);
    require(!room.contains("rescueUntil"));
    deny(41, "bindRevive", first, "INVALID_ROOM_PHASE");
    act(41, "restart");
    require(players.get(41).version == owner.version);

    act(42, "join", {{"avatarId", 8}});
    act(42, "ready", ready);
    start();
    act(41, "turn", basic);
    require(room.at("turnUid") == 42);
    act(41, "relay", relay);
    act(42, "bindRevive", second);
    act(42, "turn", basic);
    require(room.at("turnUid") == 41 && room.at("members")[1].at("avatarId") == 8);
    deny(41, "revive", empty, "PLAYER_NOT_DOWN");
    deny(42, "bindRevive", second, "PLAYER_DOWN");
    const auto deadline = room.at("turnDeadline");
    ++now;
    act(42, "revive");
    require(room.at("turnUid") == 41 && room.at("turnDeadline") == deadline);
    require(room.at("fight").at("members")[1].at("hp") == 60 && room.at("members")[0].at("revivesLeft") == 2);
    race(41, "turn", basic);
    for (int uid : {41, 42}) {
        auto player = players.get(uid);
        require(player.state.at("inventory").at("44") == (uid == 41 ? 5 : 3));
        require(player.state.at("dungeons").at("1").at("bestTurns") == 3);
    }
    act(41, "restart");
    act(42, "ready", ready);
    start();
    act(42, "bindRevive", first);
    act(41, "turn", guard);
    deny(41, "revive", empty, "REVIVE_NOT_BOUND");
    act(42, "turn", guard);
    require(room.contains("rescueUntil"));
    act(41, "leave");
    room = rooms.current(42);
    require(room.at("phase") == "abandoned" && !room.contains("rescueUntil"));
    deny(42, "revive", empty, "INVALID_ROOM_PHASE");
    require(db.healthy() && db2.healthy());

    // Hitting the turn cap is terminal even for a fully bound party.
    auto capped = rules;
    capped["combat"]["encounters"]["1"]["turnLimit"] = 1;
    domain::Players strict(db, capped);
    domain::Rooms limited(strict, clock);
    room = limited.execute(41, create).at("room");
    act(41, "ready", ready);
    room = limited.execute(41, command(room, "start")).at("room");
    act(41, "bindRevive", first);
    now += 10;
    act(41, "skip");
    require(room.at("phase") == "defeat" && !room.contains("rescueUntil"));
    check_saved(store, room, now);

    // A route may temporarily disable binding without restoring the budget.
    act(41, "restart");
    auto long_route = rules;
    long_route["dungeons"]["1"]["nextStages"] = Json::parse(R"([
        {"encounterId":1},{"encounterId":1,"revivePointId":304},{"encounterId":1}
    ])");
    domain::Players marathon(db, long_route);
    domain::Rooms extended(marathon, clock);
    act(41, "ready", ready);
    room = extended.execute(41, command(room, "start")).at("room");
    act(41, "bindRevive", first);
    act(41, "turn", guard);
    act(41, "revive");
    act(41, "turn", basic);
    require(room.at("stageCount") == 4 && room.at("stageIndex") == 2 && !room.contains("revive"));
    deny(41, "bindRevive", first, "REVIVE_UNAVAILABLE");
    act(41, "turn", basic);
    act(41, "bindRevive", {{"pointId", 304}});
    require(room.at("stageIndex") == 3 && room.at("members")[0].at("revivesLeft") == 1);
    act(41, "turn", basic);
    require(room.at("stageIndex") == 4 && !room.contains("revive"));
    act(41, "turn", basic);
    require(room.at("phase") == "cleared" && room.at("totalTurns") == 5);
}
} // namespace

int main() {
    try {
        validation();
        Temporary temp;
        run(temp.root / "dungeon.sqlite");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
