#include "example_rules.hpp"
#include "private_directory.hpp"
#include <io/xiaohua/domain/rooms.hpp>

#include <future>
#include <random>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace fs = std::filesystem;
struct Temporary {
    fs::path path = fs::temp_directory_path() / ("astaps-raid-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(path)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

template<class E = domain::Error, class F>
void denied(string_view code, F run, std::source_location at = std::source_location::current()) {
    try { run(); }
    catch (const E& e) {
        if (!code.empty() && code != e.what()) throw;
        return;
    }
    require(false, at);
}
const Json ready{{"ready", true}}, choose{{"avatarId", 7}}, basic{{"skill", "basic"}}, start{{"storyId", 10}};
const Json match{{"action", "match"}, {"args", {{"dungeonId", 5}, {"avatarId", 7}}}};
Json pattern(int step, int choice) { return {{"step", step}, {"slot", choice}}; }
Json command(const Json& room, string_view action, const Json& args = empty) {
    return {{"action", action}, {"args", args}, {"roomId", room.at("id")}, {"version", room.at("version")}};
}
Json rules() {
    auto data = examples({"scenes.json", "combat.json", "dungeons.json"});
    data["stories"]["10"] = examples({"stories.json"}).at("stories").at("10");
    data["scenes"]["1"]["onRaid"]["5"] = Json::parse(R"([{"op":"flag","flagId":952}])");
    return data;
}
void validation() {
    const auto config = rules();
    auto invalid = [&](const char* path, const Json& value, string_view code) {
        auto data = config;
        data[Json::json_pointer(path)] = value;
        denied(code, [&] { domain::Rules rejected(data); });
    };
    invalid("/dungeons/5/minPlayers", 1, "INVALID_RAID_PARTY");
    invalid("/dungeons/5/raid/steps/0/target", 1, "INVALID_RAID_PATTERN");
    invalid("/dungeons/5/raid/steps/1/target", 5, "OUT_OF_RANGE");
    invalid("/dungeons/5/raid/steps/1/seconds", 4, "OUT_OF_RANGE");
    invalid("/dungeons/5/raid/steps/1/wave", 1, "INVALID_RAID_SEQUENCE");
    invalid("/dungeons/5/raid/steps/2/stage", 3, "INVALID_RAID_SEQUENCE");
    invalid("/dungeons/5/raid/steps/2/wave", 2, "INVALID_RAID_SEQUENCE");
    invalid("/dungeons/5/raid/steps", Json::array(), "INVALID_RAID_STEPS");
    invalid("/stories/10/stages/1/id", 4, "UNKNOWN_STORY_SOURCE");
    invalid("/dungeons/5/requiresStory", 10, "CYCLIC_STORY_DUNGEON");
    invalid("/scenes/1/onRaid/4", config.at("scenes").at("1").at("onRaid").at("5"), "UNKNOWN_EVENT_SOURCE");
}

void run() {
    Temporary dir;
    const auto path = dir.path / "adventure.db";
    auto config = rules();
    storage::Repository first(path), second(path);
    domain::Players players(first, config);
    // One worker reloads the next pattern and reward during a live run.
    config["dungeons"]["5"]["raid"]["steps"][1]["target"] = 4;
    config["dungeons"]["5"]["raid"]["rewards"]["109"] = 42;
    domain::Players later(second, config);
    std::int64_t now = 1800000000;
    auto clock = [&] { return now; };
    domain::Rooms a(players, clock), b(later, clock);
    for (int uid : {11, 22}) {
        first.create_account("raid-" + std::to_string(uid), "test-password", uid);
        players.administer(uid, "avatar.grant", choose);
        players.execute(uid, "scene.enter", {{"sceneId", 1}});
        players.execute(uid, "story.start", start);
        a.execute(uid, match);
    }
    auto room = a.current(11);
    auto act = [&](int uid, string_view action, const Json& args = empty) {
        room = (uid == 11 ? a : b).execute(uid, command(room, action, args)).at("room");
    };
    auto reject = [&](int uid, string_view action, const Json& args, string_view code) {
        const auto before = room;
        denied(code, [&] { act(uid, action, args); });
        require(room == before && a.current(11) == before);
    };
    auto begin = [&] {
        act(11, "ready", ready);
        act(22, "ready", ready);
        act(11, "start");
    };
    auto prompt = [&]() -> const Json& { return room.at("raid").at("prompt"); };
    auto hit = [&] { act(domain::positive(room.at("turnUid")), "turn", basic); };
    begin();
    const auto first_fight = room.at("fight");
    require(prompt().at("required") == Json::array({11, 22}));
    require(prompt().at("kind") == "spread" && prompt().at("deadline") == now + 30);
    reject(11, "turn", basic, "RAID_PENDING");
    reject(22, "skip", empty, "RAID_PENDING");
    reject(11, "align", pattern(1, 5), "OUT_OF_RANGE");
    reject(11, "align", pattern(3, 1), "RAID_STEP_CHANGED");
    reject(11, "align", {{"step", 1}, {"slot", 1}, {"uid", 22}}, "INVALID_FIELDS");
    reject(22, "resolve", {{"step", 1}}, "RAID_NOT_EXPIRED");
    const auto before = room;
    auto submit = [&](domain::Rooms& node, int uid, int slot) {
        try {
            node.execute(uid, command(before, "align", pattern(1, slot)));
            return true;
        } catch (const storage::Conflict&) { return false; }
    };
    auto concurrent = std::async(std::launch::async, [&] { return submit(b, 22, 2); });
    const bool first_won = submit(a, 11, 1);
    require(first_won != concurrent.get());
    room = a.current(11);
    require(prompt().at("choices").size() == 1);
    reject(first_won ? 11 : 22, "align", pattern(1, 4), "RAID_ALREADY_ALIGNED");
    // Reopening the store and changing the live catalogue cannot change a prompt.
    require(domain::Rooms(later, clock).current(11) == room);
    act(first_won ? 22 : 11, "align", pattern(1, first_won ? 2 : 1));
    require(room.at("raid").at("effect").at("kind") == "exposed" && room.at("fight") == first_fight);
    reject(22, "align", pattern(1, 2), "RAID_NOT_READY");
    hit();
    const auto& outcome = room.at("fight");
    require(outcome.at("enemies").at(0).at("hp") == 0 && outcome.at("members").at(0).at("hp") == 96);
    require(room.at("raid").at("effect").at("turnsLeft") == 1);
    hit();
    require(!room.at("raid").contains("effect"));
    hit();
    require(prompt().at("target") == 2 && prompt().at("step") == 2);
    act(22, "align", pattern(2, 2));
    act(11, "align", pattern(2, 2));
    int turns = 0;
    while (room.at("stageIndex") == 1 && turns++ < 15) hit();
    require(room.at("stageIndex") == 2 && prompt().at("step") == 3);
    act(11, "align", pattern(3, 2));
    act(22, "align", pattern(3, 1));
    hit();
    const auto final = command(room, "turn", basic);
    const auto last = domain::positive(room.at("turnUid"));
    require(room.at("fight").at("enemies").at(0).at("hp") == 5);
    // The frozen award is settled once even if another server retries the last turn.
    room = b.execute(last, final).at("room");
    require(room.at("phase") == "cleared" && room.at("raid").at("cleared") == 3);
    denied<storage::Conflict>("", [&] { a.execute(last, final); });
    for (int uid : {11, 22}) {
        const auto state = players.get(uid).state;
        const auto& record = state.at("dungeons").at("5");
        require(record.at("clears") == 1 && record.at("perfectRaids") == 1);
        require(state.at("inventory").at("109") == 2 && state.at("inventory").at("110") == 1);
        require(state.at("scene").at("flags").at("952") == true);
        require(state.at("stories").at("10").contains("completedAt"));
        players.execute(uid, "story.claim", start);
        require(players.get(uid).state.at("inventory").at("103") == 2);
    }
    act(11, "restart");
    require(!room.contains("raid"));
    begin();
    act(11, "align", pattern(1, 3));
    now += 30;
    reject(22, "align", pattern(1, 1), "RAID_EXPIRED");
    act(22, "resolve", {{"step", 1}});
    require(room.at("raid").at("last").at("timeout") == true);
    require(room.at("turnDeadline") == now + 30 && room.at("turnUid") == 11);
    hit();
    require(room.at("fight").at("enemies").at(0).at("hp") == 6);
    require(room.at("fight").at("members").at(0).at("hp") == 81);
    turns = 0;
    while (!room.at("raid").contains("prompt") && turns++ < 10) hit();
    act(11, "align", pattern(2, 2));
    act(22, "align", pattern(2, 1));
    require(room.at("raid").at("cleared") == 0 && room.at("raid").at("last").at("timeout") == false);
    turns = 0;
    while (room.at("stageIndex") == 1 && turns++ < 15) hit();
    act(22, "align", pattern(3, 4));
    act(11, "align", pattern(3, 4));
    require(room.at("raid").at("effect").at("kind") == "pressure");
    hit();
    hit();
    require(room.at("phase") == "cleared" && room.at("raid").at("cleared") == 0);
    for (int uid : {11, 22}) {
        const auto state = players.get(uid).state;
        require(state.at("dungeons").at("5").at("clears") == 2);
        require(state.at("dungeons").at("5").at("perfectRaids") == 1);
        require(state.at("inventory").at("109") == 2 && state.at("inventory").at("101") == 6);
    }
    act(11, "restart");
    begin();
    const auto abandoned = command(room, "leave");
    a.execute(11, abandoned);
    const auto remaining = b.current(22);
    require(remaining.at("phase") == "abandoned" && !remaining.at("raid").contains("prompt"));
    require(first.healthy() && second.healthy());
}
} // namespace
int main() {
    validation();
    run();
}
