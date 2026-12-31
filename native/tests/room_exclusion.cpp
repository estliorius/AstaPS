#include "private_directory.hpp"
#include <io/xiaohua/domain/rooms.hpp>

#include <sqlite3.h>
#include <barrier>
#include <fstream>
#include <future>
#include <iostream>
#include <random>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
namespace fs = std::filesystem;

void require(bool ok, std::source_location source = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Room exclusion assertion at line " + std::to_string(source.line()));
}

template<class Operation>
void reject(std::string_view reason, Operation attempt,
            std::source_location source = std::source_location::current()) {
    try {
        attempt();
    } catch (const domain::Error& error) {
        if (reason == error.what()) return;
        throw std::runtime_error("Unexpected rejection at line " + std::to_string(source.line()) + ": " + error.what());
    }
    require(false, source);
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-exclusive-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

int party_tables(const fs::path& path, bool downgrade = false) {
    sqlite3* db = nullptr;
    const auto name = path.u8string();
    const auto result = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db,
                                        downgrade ? SQLITE_OPEN_READWRITE : SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> close(db, sqlite3_close_v2);
    require(result == SQLITE_OK);
    if (downgrade) require(sqlite3_exec(db, "DROP TABLE party_applications", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_stmt* raw = nullptr;
    const auto sql = "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name GLOB 'party_*'";
    require(sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) == SQLITE_OK);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> done(raw, sqlite3_finalize);
    require(sqlite3_step(raw) == SQLITE_ROW);
    return sqlite3_column_int(raw, 0);
}

Json examples() {
    Json result = Json::object();
    const auto dir = fs::path(__FILE__).parent_path().parent_path() / "examples";
    for (const auto name : {"workshop.json", "facilities.json"}) {
        std::ifstream file(dir / name);
        require(file.good());
        result.update(Json::parse(file));
    }
    result["combat"]["encounters"]["1"]["waves"][0][0]["attack"] = 5000;
    result["dungeons"]["1"] = Json::parse(R"({
        "name":"guard","encounterId":1,"minPlayers":1,"maxPlayers":4,"turnSeconds":30,
        "revive":{"pointId":301,"perPlayer":2,"hpPercent":60}
    })");
    return result;
}

const Json empty = Json::object(), ready{{"ready", true}}, avatar{{"avatarId", 7}}, guard{{"skill", "guard"}};
const Json combat{{"encounterId", 1}, {"avatarId", 7}}, field{{"fieldId", 1}, {"avatarId", 7}};
const Json tower{{"floorId", 1}, {"avatarIds", {7}}}, challenge = Json::parse(R"({"difficulty":1,"teams":[[7],[8]]})");
const Json chair{{"chairId", 61}}, car{{"vehicleId", 81}, {"stationId", 1}};
const Json create{{"action", "create"}, {"args", {{"dungeonId", 1}, {"avatarId", 7}, {"public", true}}}};
constexpr auto occupied = "PLAYER_OCCUPIED", in_party = "ROOM_BATTLE_ACTIVE";

Json command(const Json& room, std::string_view action, const Json& args = empty) {
    return {{"action", action}, {"args", args}, {"roomId", room.at("id")}, {"version", room.at("version")}};
}

void run(const fs::path& root) {
    using namespace std::chrono;
    const auto path = root / "players.sqlite";
    const auto rules = examples();
    storage::Repository db(path), peer(path);
    domain::Players players(db, rules), other(peer, rules);
    for (auto uid : {41, 42}) {
        db.create_account("crew-" + std::to_string(uid), "local test password", uid);
        players.administer(uid, "avatar.grant", avatar);
        players.administer(uid, "avatar.grant", {{"avatarId", 8}});
        players.execute(uid, "scene.enter", {{"sceneId", 1}});
    }
    other.execute(42, "combat.start", combat);
    other.execute(42, "combat.retreat", empty);
    require(party_tables(path) == 0);

    const auto wall = duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
    std::int64_t now = wall + 300;
    domain::Rooms rooms(players, [&] { return now; });
    auto room = rooms.execute(41, create).at("room");
    auto act = [&](int uid, std::string_view action, const Json& args = empty) {
        room = rooms.execute(uid, command(room, action, args)).at("room");
    };
    act(42, "join", avatar);
    act(41, "ready", ready);
    act(42, "ready", ready);
    auto busy_guest = [&](std::string_view start, const Json& args, std::string_view stop, const Json& done = empty) {
        const auto saved = other.execute(42, start, args);
        const auto before = room;
        reject(occupied, [&] { act(41, "start"); });
        require(rooms.current(41) == before && players.get(42).version == saved.version);
        other.execute(42, stop, done);
    };
    const Json water{{"position", {0, 0, -3}}}, shore{{"position", {0, 0, 0}}};
    busy_guest("scene.move", water, "scene.move", shore);
    busy_guest("combat.start", combat, "combat.retreat");
    busy_guest("field.start", field, "field.retreat");
    const Json trial{{"trialId", 301}};
    busy_guest("trials.enter", trial, "trials.exit");
    busy_guest("tower.select", tower, "tower.retreat");
    busy_guest("challenge.enter", challenge, "challenge.terminate");
    other.execute(42, "facilities.reserve", chair);
    busy_guest("facilities.sit", chair, "facilities.stand", chair);
    auto vehicle = other.execute(42, "facilities.create", car);
    const Json onboard{{"entityId", vehicle.state.at("facilities").at("vehicle").at("entityId")}};
    busy_guest("facilities.board", onboard, "facilities.leave", onboard);
    other.execute(42, "facilities.reserve", chair);

    // The personal batch started in the lobby. Its private final state no
    // longer contains active combat when the host starts on another node.
    const auto before = other.get(42);
    domain::Players::Transaction batch(other, 42, before.version);
    batch.apply("combat.start", combat);
    batch.apply("combat.retreat", empty);
    act(41, "start");
    reject(in_party, [&] { batch.commit(); });
    require(players.get(42).state == before.state && players.get(42).version == before.version);
    reject(in_party, [&] { other.execute(42, "facilities.sit", chair); });
    reject(in_party, [&] { other.execute(42, "facilities.board", onboard); });
    reject(in_party, [&] { players.execute(41, "facilities.reserve", chair); });
    reject(in_party, [&] { players.execute(41, "facilities.create", car); });
    reject(in_party, [&] { other.execute(42, "scene.move", water); });
    reject(in_party, [&] { other.execute(42, "scene.tick", empty); });
    reject(in_party, [&] { other.execute(42, "trials.enter", trial); });
    reject(in_party, [&] { other.execute(42, "field.start", field); });
    reject(in_party, [&] { other.execute(42, "tower.select", tower, before.version); });
    reject(in_party, [&] { other.execute(42, "challenge.enter", challenge); });
    reject(in_party, [&] { other.administer(42, "combat.start", combat); });
    reject(in_party, [&] { other.execute_many(42, "combat.start", Json::array({combat}), before.version); });
    domain::Players::Transaction preview(other, 42, before.version);
    preview.apply("field.start", field);
    preview.apply("field.retreat", empty);
    reject(in_party, [&] { preview.preview(); });
    domain::Players::Transaction facilities(other, 42, before.version);
    facilities.apply("facilities.board", onboard);
    facilities.apply("facilities.leave", onboard);
    reject(in_party, [&] { facilities.commit(); });
    require(players.get(42).state == before.state && players.get(42).version == before.version);
    require(rooms.current(41) == room);

    // A legacy deployment may have no application table. Reading its room
    // index for an occupancy check must not trigger a migration under lock.
    const auto legacy = root / "legacy.sqlite";
    db.backup(legacy);
    const auto count = party_tables(legacy, true);
    storage::Repository old(legacy, storage::Repository::Open::existing);
    domain::Players upgraded(old, rules);
    reject(in_party, [&] { upgraded.execute(42, "combat.start", combat); });
    require(count > 0 && party_tables(legacy) == count);

    auto normal = other.execute(42, "profile.update", {{"signature", "still available"}}, before.version);
    require(normal.version == before.version + 1 && rooms.current(41) == room);
    act(41, "bindRevive", {{"pointId", 301}});
    act(41, "turn", guard);
    act(42, "turn", guard);
    require(room.at("phase") == "defeat" && room.contains("rescueUntil"));
    // The second player cannot personally revive but might be restored on
    // the next stage. The whole team stays reserved during rescue.
    reject(in_party, [&] { other.execute(42, "combat.start", combat); });
    act(41, "revive");
    reject(in_party, [&] { other.execute(42, "combat.start", combat); });
    act(41, "leave");
    room = rooms.current(42);
    require(room.at("phase") == "abandoned");
    other.execute(42, "combat.start", combat);
    other.execute(42, "combat.retreat", empty);
    act(42, "leave");

    // Two independent connections compete for the very same character.
    // Both requests are valid in the lobby and neither can force a retry.
    for (int round = 0; round < 8; ++round) {
        room = rooms.execute(41, create).at("room");
        act(41, "ready", ready);
        const auto request = command(room, "start");
        const auto version = other.get(41).version;
        std::barrier gate(2);
        auto race = [&](bool solo) {
            gate.arrive_and_wait();
            try {
                if (solo) other.execute(41, "combat.start", combat, version);
                else rooms.execute(41, request);
                return true;
            } catch (const storage::Conflict&) {
                return false;
            } catch (const domain::Error& error) {
                require(std::string_view(error.what()) == (solo ? in_party : occupied));
                return false;
            }
        };
        auto contender = std::async(std::launch::async, race, true);
        const auto party_won = race(false);
        require(contender.get() != party_won);
        room = rooms.current(41);
        require((room.at("phase") == "active") == party_won);
        require(other.get(41).version == version + (party_won ? 0 : 1));
        if (!party_won) other.execute(41, "combat.retreat", empty);
        act(41, "leave");
    }

    // Simulate an earlier room worker still processing a rescue while the
    // personal clock already sees the window as expired.
    now = wall - 120;
    room = rooms.execute(41, create).at("room");
    act(41, "ready", ready);
    act(41, "start");
    act(41, "bindRevive", {{"pointId", 301}});
    act(41, "turn", guard);
    require(room.at("rescueUntil") < wall);
    other.execute(41, "combat.start", combat);
    reject(occupied, [&] { act(41, "revive"); });
    act(41, "leave");
    other.execute(41, "combat.retreat", empty);

    now = wall - 3600;
    room = rooms.execute(41, create).at("room");
    act(41, "ready", ready);
    act(41, "start");
    require(room.at("expiresAt") < wall);
    other.execute(41, "combat.start", combat);
    reject("ROOM_EXPIRED", [&] { act(41, "turn", guard); });
    require(db.healthy() && peer.healthy());
}
} // namespace

int main() {
    try {
        Temporary temp;
        run(temp.root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
