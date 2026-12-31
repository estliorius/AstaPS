#include "example_rules.hpp"
#include "private_directory.hpp"
#include <io/xiaohua/domain/rooms.hpp>
#include <io/xiaohua/protocol/dispatcher.hpp>
#include <future>
#include <random>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace fs = std::filesystem;

struct Directory {
    fs::path root = fs::temp_directory_path() / ("astaps-admission-" + std::to_string(std::random_device{}()));
    Directory() { require(test::create_private_directory(root)); }
    ~Directory() {
        std::error_code ignore;
        fs::remove_all(root, ignore);
    }
};

const Json choose{{"avatarId", 7}}, ready{{"ready", true}};
const Json match{{"action", "match"}, {"args", {{"dungeonId", 4}, {"avatarId", 7}}}};
const Json lobby{{"action", "create"}, {"args", {{"dungeonId", 4}, {"avatarId", 7}, {"public", true}}}};
const Json hidden{{"action", "create"}, {"args", {{"dungeonId", 4}, {"avatarId", 7}}}};
Json cmd(const Json& room, string_view action, const Json& args = empty) {
    return {{"action", action}, {"args", args}, {"roomId", room.at("id")}, {"version", room.at("version")}};
}
template<class F>
void reject(string_view code, F fn, std::source_location at = std::source_location::current()) {
    try { fn(); }
    catch (const domain::Error& e) {
        if (code != e.what()) throw;
        return;
    }
    require(false, at);
}

void test_admission() {
    Directory directory;
    const auto file = directory.root / "room.db";
    storage::Repository db(file), other(file);
    auto rules = examples({"dungeons.json", "combat.json"});
    rules["dungeons"]["4"]["abandonSeconds"] = 3601;
    reject("OUT_OF_RANGE", [&] { domain::Rules invalid(rules); });
    rules["dungeons"]["4"]["abandonSeconds"] = 60;
    domain::Players players(db, rules);
    for (const int id : {11, 22}) {
        db.create_account("guard-" + std::to_string(id), "test-only-password", id);
        players.administer(id, "avatar.grant", choose);
    }
    std::int64_t now = 1700000000;
    auto clock = [&] { return now; };
    domain::Rooms first(players, clock);
    // A reload affects new fights only.
    rules["dungeons"]["4"].erase("abandonSeconds");
    domain::Players copy(other, rules);
    domain::Rooms second(copy, clock);
    auto op = [&](int id, string_view action, const Json& args = empty) {
        return first.execute(id, cmd(first.current(id), action, args)).at("room");
    };
    const auto baseline = players.get(22);
    first.execute(11, lobby);
    second.execute(22, match);
    op(22, "leave");
    require(!first.cooldown(22));
    second.execute(22, match);
    op(11, "ready", ready);
    op(22, "ready", ready);
    const auto battle = op(11, "start");
    const auto stale = cmd(battle, "leave");
    op(11, "chat", {{"text", "safe"}});
    try {
        second.execute(22, stale);
        require(false);
    } catch (const storage::Conflict&) {}
    require(!first.cooldown(22));
    const auto current = cmd(first.current(22), "leave");
    auto leave = [&](domain::Rooms& rooms) {
        try {
            return rooms.execute(22, current).at("room").is_null();
        } catch (const storage::Conflict&) {
            return false;
        } catch (const domain::Error& error) {
            if (string_view(error.what()) != "NOT_IN_ROOM") throw;
            return false;
        }
    };
    auto race = std::async(std::launch::async, [&] { return leave(second); });
    const bool committed = leave(first);
    require(race.get() != committed);
    require(first.current(11).at("phase") == "abandoned" && first.current(22).is_null());
    require(!first.cooldown(11) && second.cooldown(22).value().expires == now + 60);
    const auto limit = second.view(22).at("publicCooldown");
    require(limit.at("expiresAt") == now + 60 && limit.at("dungeonId") == 4);
    require(players.get(22).state == baseline.state && players.get(22).version == baseline.version);
    protocol::Registry registry;
    protocol::Dispatcher dispatcher(registry, players, nullptr, nullptr, &first);
    const auto request = protocol::Frame{registry.id("PlayerGetForceQuitBanInfoReq").value(), {}, {}};
    const auto result = dispatcher.dispatch(22, request, {});
    require(!result.revision && registry.name(result.frame.opcode) == "PlayerGetForceQuitBanInfoRsp");
    const auto body = registry.decode("PlayerGetForceQuitBanInfoRsp", result.frame.body);
    require(body.at("match_id") == 4 && body.at("expire_time") == now + 60);
    reject("PUBLIC_MATCH_COOLDOWN", [&] { first.execute(22, match); });
    reject("PUBLIC_MATCH_COOLDOWN", [&] { second.execute(22, lobby); });
    op(11, "leave");
    auto room = first.execute(11, lobby).at("room");
    reject("PUBLIC_MATCH_COOLDOWN", [&] { first.execute(22, cmd(room, "join", choose)); });
    op(11, "leave");
    auto controlled = lobby;
    controlled["args"]["approval"] = true;
    room = second.execute(11, controlled).at("room");
    reject("PUBLIC_MATCH_COOLDOWN", [&] { first.execute(22, cmd(room, "apply", {{"targetUid", 11}})); });
    op(11, "leave");
    // Private multiplayer and solo play stay available.
    first.execute(11, hidden);
    room = op(11, "invite", {{"uid", 22}});
    second.execute(22, cmd(room, "join", choose));
    op(11, "ready", ready);
    op(22, "ready", ready);
    op(11, "start");
    ++now;
    op(22, "leave");
    require(first.cooldown(22).value().expires == now + 59);
    first.execute(22, {{"action", "quickOpen"}, {"args", {{"dungeonId", 1}}}});
    require(first.current(22).at("phase") == "active");
    op(22, "leave");
    require(db.healthy());
    const auto backup = directory.root / "backup.db", restored = directory.root / "copy.db";
    db.backup(backup);
    storage::Repository::restore(backup, restored);
    storage::Repository restored_db(restored);
    require(storage::RoomStore(restored_db).cooldown(22, now).value().expires == now + 59);
    now += 58;
    reject("PUBLIC_MATCH_COOLDOWN", [&] { first.execute(22, match); });
    ++now;
    require(!first.cooldown(22));
    require(second.execute(22, match).at("room").at("phase") == "lobby");
    first.purge();
    require(db.healthy());
}
} // namespace
int main() { test_admission(); }
