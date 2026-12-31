#include "example_rules.hpp"
#include "private_directory.hpp"
#include <io/xiaohua/domain/rooms.hpp>

#include <barrier>
#include <future>
#include <iostream>
#include <random>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace fs = std::filesystem;

const Json rules = Json::parse(R"({
  "economy":{"slots":1},
  "combat":{"encounters":{
    "1":{"name":"bank","turnLimit":9,"waves":[[{"name":"guard","hp":32,"attack":5000}]]},
    "2":{"name":"pier","turnLimit":3,"waves":[[{"name":"block","hp":1,"attack":1}]]}
  }},
  "dungeons":{"4":{"name":"watch","encounterId":1,"minPlayers":2,"maxPlayers":4,"turnSeconds":10,
    "coop":{"pointId":401,"required":2,"rescues":1,"hpPercent":50,"rewards":{"44":3}},
    "rewards":{"44":2},"firstRewards":{"44":1}}},
  "stories":{
    "1":{"title":"Keep watch","start":1,"stages":{
      "1":{"type":"objective","text":"Guard","signal":"dungeon.clear","id":4,"target":1,"next":2},
      "2":{"type":"ending","text":"Safe"}}},
    "2":{"title":"Share watch","start":1,"stages":{
      "1":{"type":"objective","text":"Work together","signal":"dungeon.coop","id":4,"target":1,"next":2},
      "2":{"type":"ending","text":"Both lights are on"}}}
  }
})");
const Json point{{"pointId", 401}}, ready{{"ready", true}}, basic{{"skill", "basic"}}, guard{{"skill", "guard"}};
const Json host{{"uid", 41}}, guest{{"uid", 42}}, third{{"uid", 43}};
const Json create{{"action", "create"}, {"args", {{"dungeonId", 4}, {"avatarId", 7}, {"public", true}}}};

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-coop-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void validation() {
    auto invalid = [](auto edit, std::source_location source = std::source_location::current()) {
        auto config = rules;
        edit(config["dungeons"]["4"]);
        try {
            domain::Rules rejected(config);
        } catch (const domain::Error&) {
            return;
        }
        require(false, source);
    };
    invalid([](Json& def) { def["coop"]["pointId"] = 0; });
    invalid([](Json& def) { def["coop"]["required"] = 1; });
    invalid([](Json& def) { def["coop"]["required"] = 3; });
    invalid([](Json& def) { def["coop"]["rescues"] = 4; });
    invalid([](Json& def) { def["coop"]["hpPercent"] = 101; });
    invalid([](Json& def) { def["coop"]["qualified"] = true; });
    invalid([](Json& def) { def["coop"]["rewards"]["44"] = INT32_MAX; });
    invalid([](Json& def) { def["revive"] = {{"pointId", 401}, {"hpPercent", 40}, {"perPlayer", 1}}; });
}

Json command(const Json& room, string_view action, const Json& args = empty) {
    return {{"roomId", room.at("id")}, {"version", room.at("version")}, {"action", action}, {"args", args}};
}

void run(const fs::path& root) {
    const auto path = root / "players.sqlite";
    std::int64_t now = 2000000000;
    auto clock = [&] { return now; };
    storage::Repository db(path), other(path);
    domain::Players players(db, rules);
    domain::Rooms rooms(players, clock);
    // A node with a different point definition must honor the frozen run.
    auto changed = rules;
    changed["dungeons"]["4"]["coop"]["pointId"] = 999;
    changed["dungeons"]["4"]["coop"]["rewards"]["44"] = 9;
    domain::Players second(other, changed);
    domain::Rooms node(second, clock);
    for (int uid : {41, 42, 43, 44}) {
        db.create_account("crew-" + std::to_string(uid), "test password", uid);
        players.administer(uid, "avatar.grant", {{"avatarId", 7}});
        players.execute(uid, "story.start", {{"storyId", 1}});
        players.execute(uid, "story.start", {{"storyId", 2}});
    }
    const Json full{{"items", {{"8", 1}}}};
    players.administer(42, "inventory.give", full);
    auto room = rooms.execute(41, create).at("room");
    auto act = [&](int uid, string_view action, const Json& args = empty) {
        room = rooms.execute(uid, command(room, action, args)).at("room");
    };
    auto denied = [&](int uid, string_view action, const Json& args, string_view reason,
                      std::source_location source = std::source_location::current()) {
        auto before = players.get(uid);
        try {
            node.execute(uid, command(room, action, args));
        } catch (const domain::Error& error) {
            if (reason != error.what())
                throw std::runtime_error("Unexpected rejection at " + std::to_string(source.line()) + ": " + error.what());
            require(rooms.current(41) == room && players.get(uid).version == before.version, source);
            return;
        }
        require(false, source);
    };
    auto race = [&](int uid, string_view action, const Json& args) {
        const auto intent = command(room, action, args);
        std::barrier gate(2);
        auto compete = [&](domain::Rooms& service) {
            gate.arrive_and_wait();
            try {
                service.execute(uid, intent);
                return true;
            } catch (const storage::Conflict&) {
                return false;
            }
        };
        auto contender = std::async(std::launch::async, compete, std::ref(node));
        auto accepted = compete(rooms);
        require(contender.get() != accepted);
        room = rooms.current(41);
        require(node.current(41) == room);
    };
    auto prepare = [&] {
        for (auto uid : {41, 42, 43}) act(uid, "ready", ready);
        act(41, "start");
        require(room.at("coop").at("contributors").empty() && !room.at("coop").contains("startedBy"));
    };
    for (int uid : {42, 43}) act(uid, "join", {{"avatarId", 7}});
    denied(42, "startCoop", point, "INVALID_ROOM_PHASE");
    prepare();
    require(storage::RoomStore(db).current(41, now)->state.at("fight").at("roomRulesVersion") == 3);
    denied(44, "startCoop", point, "NOT_IN_ROOM");
    denied(41, "handoff", guest, "COOP_NOT_STARTED");
    denied(41, "rescue", third, "COOP_NOT_STARTED");
    denied(42, "startCoop", {{"pointId", 999}}, "COOP_POINT_MISMATCH");
    denied(41, "startCoop", {{"pointId", 401}, {"qualified", true}}, "INVALID_FIELDS");
    race(42, "startCoop", point);
    require(room.at("coop").at("startedBy") == 42);
    denied(41, "startCoop", point, "COOP_ALREADY_STARTED");
    denied(41, "handoff", host, "SELF_TARGET");
    denied(41, "handoff", {{"uid", 44}}, "TARGET_NOT_IN_ROOM");
    denied(42, "handoff", host, "TURN_REQUIRED");
    denied(41, "rescue", guest, "TARGET_NOT_DOWN");
    denied(41, "rescue", {{"uid", 42}, {"hp", 100}}, "INVALID_FIELDS");
    const auto deadline = room.at("turnDeadline");
    ++now;
    race(41, "handoff", guest);
    require(room.at("turnDeadline") == deadline && room.at("turnUid") == 42);
    require(room.at("coop").at("handoffFrom") == 41 && room.at("coop").at("handedBy") == Json::array({41}));
    denied(42, "handoff", third, "HANDOFF_PENDING");
    denied(41, "turn", basic, "TURN_REQUIRED");

    // Session rotation and reconnect keep the same seat, deadline and version.
    const auto old = db.login("crew-42", "test password").value();
    const auto current = other.login("crew-42", "test password").value();
    require(!db.validate(old.token) && db.validate(current.token)->uid == 42);
    require(node.current(42) == room && db.revoke(current.token));
    now += 9;
    denied(42, "handoff", third, "TURN_EXPIRED");
    act(43, "skip");
    require(room.at("turnUid") == 43 && !room.at("coop").contains("handoffFrom"));
    require(room.at("coop").at("contributors").empty() && room.at("fight").at("members")[1].at("hp") == 0);
    denied(43, "handoff", guest, "TARGET_DOWN");
    denied(42, "rescue", third, "PLAYER_DOWN");
    race(43, "rescue", guest);
    require(room.at("coop").at("rescuesLeft") == 0 && room.at("fight").at("members")[1].at("hp") == 50);
    require(room.at("turnUid") == 43 && room.at("turnDeadline") == now + 10);
    denied(43, "rescue", guest, "TARGET_NOT_DOWN");
    act(43, "handoff", host);
    act(41, "turn", basic);
    require(room.at("coop").at("contributors") == Json::array({41}) && room.at("coop").at("qualified") == false);
    denied(42, "rescue", host, "RESCUE_EXHAUSTED");

    const auto backup = root / "in-progress.sqlite", restored = root / "resumed.sqlite";
    db.backup(backup);
    storage::Repository::restore(backup, restored);
    {
        storage::Repository replay(restored, storage::Repository::Open::existing);
        domain::Players participants(replay, changed);
        domain::Rooms resumed(participants, clock);
        require(resumed.current(42) == room);
        resumed.execute(42, command(room, "turn", basic));
        require(participants.get(41).state.at("inventory").at("44") == 6);
        require(participants.get(43).state.at("inventory").at("44") == 3);
    }
    race(42, "turn", basic);
    require(room.at("phase") == "cleared" && room.at("coop").at("qualified") == true);
    require(room.at("coop").at("contributors") == Json::array({41, 42}));
    denied(41, "rescue", guest, "INVALID_ROOM_PHASE");
    for (int uid : {41, 42, 43}) {
        const auto state = players.get(uid).state;
        const auto& record = state.at("dungeons").at("4");
        require(state.at("stories").at("1").at("completedAt") == now && record.at("clears") == 1);
        const auto& quest = state.at("stories").at("2");
        if (uid == 43) require(!quest.contains("completedAt") && quest.at("stageId") == 1);
        else require(quest.at("completedAt") == now);
        require(record.value("coopClears", 0) == (uid == 43 ? 0 : 1));
        if (uid == 42) require(record.at("pendingRewards").at("44") == 6);
        else require(state.at("inventory").at("44") == (uid == 43 ? 3 : 6));
    }
    players.execute(42, "inventory.discard", full);
    players.execute(42, "dungeon.claim", {{"dungeonId", 4}});
    require(players.get(42).state.at("inventory").at("44") == 6);

    // One account acting twice via a handoff is still just one contributor.
    act(41, "restart");
    require(!room.contains("coop"));
    prepare();
    act(41, "startCoop", point);
    act(41, "turn", basic);
    act(42, "rescue", host);
    act(42, "handoff", host);
    act(41, "turn", basic);
    require(room.at("phase") == "cleared" && room.at("coop").at("qualified") == false);
    require(room.at("coop").at("contributors") == Json::array({41}));
    require(players.get(41).state.at("inventory").at("44") == 8);
    require(players.get(41).state.at("dungeons").at("4").at("coopClears") == 1);

    act(41, "restart");
    prepare();
    act(41, "startCoop", point);
    act(41, "turn", guard);
    act(42, "rescue", host);
    act(42, "handoff", host);
    act(41, "turn", guard);
    denied(42, "handoff", third, "HANDOFF_USED");
    act(42, "turn", guard);
    act(43, "turn", guard);
    require(room.at("phase") == "defeat" && room.at("coop").at("qualified") == true);
    denied(41, "rescue", guest, "INVALID_ROOM_PHASE");
    require(!players.get(43).state.at("stories").at("2").contains("completedAt"));
    require(players.get(41).state.at("inventory").at("44") == 8);

    // A stage boundary preserves the objective and never recharges aid.
    act(41, "restart");
    auto chained = rules;
    chained["dungeons"]["4"]["nextStages"] = Json::array({{{"encounterId", 2}}});
    domain::Players organizers(db, chained);
    domain::Rooms extended(organizers, clock);
    for (auto uid : {41, 42, 43}) act(uid, "ready", ready);
    room = extended.execute(41, command(room, "start")).at("room");
    act(41, "startCoop", point);
    act(41, "turn", basic);
    act(42, "rescue", host);
    act(42, "turn", basic);
    require(room.at("stageIndex") == 2 && room.at("coop").at("rescuesLeft") == 0);
    require(room.at("coop").at("contributors") == Json::array({41, 42}));
    act(43, "turn", basic);
    require(room.at("phase") == "cleared" && players.get(43).state.at("inventory").at("44") == 10);
    require(players.get(43).state.at("stories").at("2").at("completedAt") == now);
    require(db.healthy() && other.healthy());
}
} // namespace

int main() {
    try {
        validation();
        Temporary temp;
        run(temp.root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
