#include "example_rules.hpp"
#include <io/xiaohua/domain/beacons.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace lights = domain::beacons;

namespace {
constexpr auto save = "beacons.save", start = "beacons.start", tap = "beacons.tap", finish = "beacons.settle";
constexpr auto claim = "beacons.claim", cancel = "beacons.cancel", remove_course = "beacons.delete";
Json begin(int course, bool practice = false) {
    return {{"courseId", course}, {"version", 1}, {"practice", practice}};
}
Json press(int run, int index, int sequence, const char* direction) {
    return {{"runId", run}, {"index", index}, {"sequence", sequence}, {"direction", direction}};
}
Json run_id(int id) { return {{"runId", id}}; }

template<class Fn>
void denied(string_view expected, Fn&& fn) {
    try {
        fn();
    } catch (const domain::Error& error) {
        if (error.what() == expected) return;
        throw;
    }
    throw std::runtime_error("Expected " + std::string(expected));
}
} // namespace

int main() {
    auto rules = examples({"beacons.json"});
    rules["beacons"]["dailyLimit"] = 1;
    lights::validate(rules);
    lights::validate(empty);
    require(lights::catalog(rules) == rules.at("beacons") && lights::catalog(empty).empty());
    auto invalid = [&](auto change, string_view code) {
        auto bad = rules;
        change(bad.at("beacons").at("courses").at("971"));
        denied(code, [&] { lights::validate(bad); });
    };
    invalid([](Json& c) { c["points"][1]["offset"] = 5; }, "BEACON_PATTERN");
    invalid([](Json& c) { c["points"][2]["offset"] = 12; }, "BEACON_PATTERN");
    invalid([](Json& c) { c["points"][0]["direction"] = "elsewhere"; }, "BEACON_DIRECTION");
    invalid([](Json& c) { c["requiresCourse"] = 972; }, "BEACON_CYCLE");
    invalid([](Json& c) { c["requiresCourse"] = 998; }, "BEACON_UNKNOWN");
    invalid([](Json& c) { c["passHits"] = 4; }, "OUT_OF_RANGE");
    invalid([](Json& c) { c["rewards"] = empty; }, "INVALID_ITEMS");

    Json state{{"inventory", {{"101", 1}}}};
    domain::Signals signals;
    auto run = [&](string_view action, const Json& args, std::int64_t now) {
        require(lights::apply(state, action, args, rules, now, false, signals));
    };
    auto reject = [&](string_view action, const Json& args, std::int64_t now, string_view code) {
        const auto before = state;
        const auto count = signals.size();
        denied(code, [&] { run(action, args, now); });
        require(state == before && count == signals.size());
    };
    const Json reward{{"courseId", 971}};
    require(!lights::apply(state, "daily.claim", empty, empty, 1, false, signals));
    denied("BEACONS_DISABLED", [&] { lights::apply(state, start, begin(971), empty, 1, false, signals); });
    require(lights::collection(state, rules).size() == 2);
    reject(start, begin(972), 1, "BEACON_LOCKED");
    reject(start, begin(900001), 1, "BEACON_UNKNOWN");
    reject(claim, reward, 1, "BEACON_NO_REWARD");
    state["combat"]["active"] = empty;
    reject(start, begin(971), 1, "BATTLE_IN_PROGRESS");
    state.erase("combat");

    // This attempt crosses the daily reset. Its quota stays on the start day.
    run(start, begin(971), 71990);
    reject(start, begin(971), 71990, "BEACON_ACTIVE");
    reject(tap, press(1, 1, 1, "north"), 71991, "BEACON_EARLY");
    reject(tap, press(1, 2, 1, "north"), 71992, "BEACON_INDEX");
    reject(tap, press(1, 1, 1, "up"), 71992, "BEACON_DIRECTION");
    auto forged = press(1, 1, 1, "north");
    forged["at"] = 71992;
    reject(tap, forged, 71992, "INVALID_FIELDS");
    run(tap, press(1, 1, 1, "north"), 71992);
    reject(tap, press(1, 1, 1, "north"), 71992, "BEACON_SEQUENCE");
    reject(tap, press(1, 2, 2, "west"), 71992, "BEACON_EARLY");
    run(tap, press(1, 2, 2, "east"), 71997);
    reject(tap, press(1, 2, 3, "west"), 71997, "BEACON_INDEX");
    reject(finish, run_id(1), 71998, "BEACON_RUNNING");
    state = Json::parse(state.dump());
    reject(tap, press(1, 3, 3, "east"), 71996, "CLOCK_ROLLBACK");
    run(tap, press(1, 3, 3, "east"), 72005);
    reject(finish, {{"runId", 1}, {"score", 9000}}, 72005, "INVALID_FIELDS");
    run(finish, run_id(1), 72005);
    const auto first = state.at("beacons");
    require(first.at("last").at("score") == 220 && first.at("last").at("bestStreak") == 1);
    require(first.at("last").at("hits") == 2 && first.at("last").at("log").at(1).at("status") == "wrong");
    require(first.at("daily").at("period") == 0 && first.at("pending").contains("971"));
    require(signals.size() == 1 && signals.front().type == "beacons.pass" && signals.front().id == 971);
    reject(finish, run_id(1), 72005, "BEACON_INACTIVE");
    rules["economy"] = {{"slots", 1}};
    reject(claim, reward, 72005, "INVENTORY_FULL");
    rules.erase("economy");
    rules["beacons"]["courses"]["971"]["rewards"]["109"] = 4;
    run(claim, reward, 72006);
    require(state.at("inventory").at("109") == 1);
    reject(claim, reward, 72006, "BEACON_NO_REWARD");

    run(start, begin(971), 72010);
    reject(tap, press(1, 1, 1, "north"), 72012, "BEACON_STALE");
    reject(tap, press(2, 1, 1, "north"), 72015, "BEACON_INDEX");
    run(tap, press(2, 2, 1, "west"), 72017);
    run(tap, press(2, 3, 2, "east"), 72023);
    run(finish, run_id(2), 72023);
    const auto second = state.at("beacons");
    require(second.at("last").at("log").front().at("status") == "miss");
    require(second.at("records").at("971").at("bestScore") == 240 && second.at("pending").empty());
    require(second.at("last").at("isNewRecord") && second.at("daily").at("period") == 1 && signals.size() == 1);
    reject(start, begin(972), 72024, "BEACON_LIMIT");
    run(start, begin(972, true), 72024);
    reject(tap, press(3, 4, 1, "east"), 72045, "BEACON_FINISHED");
    run(finish, run_id(3), 72045);
    require(!state.at("beacons").at("records").contains("972"));
    require(state.at("beacons").at("last").at("score") == 0);

    Json custom = rules.at("beacons").at("courses").at("971");
    custom["slot"] = 1;
    custom["version"] = 0;
    reject(save, custom, 72046, "INVALID_FIELDS");
    custom.erase("rewards");
    run(save, custom, 72046);
    require(lights::collection(state, rules).size() == 3);
    reject(save, custom, 72046, "BEACON_STALE");
    custom["version"] = 1;
    reject(save, custom, 72046, "BEACON_UNCHANGED");
    run(start, begin(900001), 72050);
    const Json deletion{{"slot", 1}, {"version", 1}};
    reject(remove_course, deletion, 72050, "BEACON_ACTIVE");
    run(tap, press(4, 1, 1, "north"), 72052);
    run(tap, press(4, 2, 2, "west"), 72057);
    run(finish, run_id(4), 72066);
    require(state.at("beacons").at("records").at("900001").at("bestScore") == 240);
    require(state.at("beacons").at("last").at("passed") && signals.size() == 1);
    reject(claim, {{"courseId", 900001}}, 72066, "BEACON_NO_REWARD");
    run(remove_course, deletion, 72066);
    require(!state.at("beacons").at("records").contains("900001"));
    reject(save, custom, 72066, "BEACON_STALE");
    custom["version"] = 2;
    run(save, custom, 72067);
    reject(start, begin(900001), 72067, "BEACON_STALE");

    run(start, begin(972), 158400);
    rules["beacons"]["courses"]["972"]["version"] = 2;
    reject(finish, run_id(5), 158421, "BEACON_STALE");
    rules = empty;
    run(cancel, run_id(5), 158421);
    require(!state.at("beacons").contains("active") && state.at("beacons").at("daily").at("count") == 1);
}
