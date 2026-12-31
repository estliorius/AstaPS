#include <io/xiaohua/domain/navigation.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Navigation assertion failed at line " + std::to_string(at.line()));
}

template<typename F>
void reject(std::string_view code, F&& run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (code == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json example(const char* file) {
    std::ifstream input(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / file);
    require(input.good());
    return Json::parse(input);
}

const Json empty = Json::object();

void clocks() {
    auto rules = example("navigation.json");
    navigation::validate(rules);
    navigation::validate(empty);
    require(navigation::catalog(empty) == empty);
    require(navigation::catalog(rules) == rules.at("navigation"));
    auto invalid = [&](const char* name, const Json& value, std::string_view code) {
        auto changed = rules;
        changed["navigation"][name] = value;
        reject(code, [&] { navigation::validate(changed); });
    };
    invalid("secondsPerMinute", 0, "OUT_OF_RANGE");
    invalid("startMinute", 1440, "OUT_OF_RANGE");
    invalid("startMinute", 3.25, "INVALID_NUMBER");
    invalid("maxAdvanceMinutes", UINT64_MAX, "INVALID_NUMBER");
    invalid("allowPause", 1, "INVALID_CLOCK");
    invalid("sunrise", 1080, "INVALID_DAYLIGHT");
    invalid("lockedQuests", {1}, "INVALID_CLOCK_QUESTS");

    auto state = empty;
    require(!navigation::apply(state, "clock.fake", empty, rules, 0, false));
    reject("CLOCK_DISABLED", [&] { navigation::apply(state, "clock.sync", empty, empty, 0, false); });
    std::int64_t now = 100;
    auto run = [&](std::string_view action, const Json& args) -> const Json& {
        require(navigation::apply(state, action, args, rules, now, false));
        return state.at("navigation");
    };
    auto denied = [&](std::string_view code, std::string_view action, const Json& args) {
        auto before = state;
        reject(code, [&] { run(action, args); });
        require(before == state);
    };
    require(run("clock.sync", empty).at("minute") == 360);
    require(state.at("navigation").at("isDay"));
    now = 101;
    require(run("clock.sync", empty).at("remainderSeconds") == 1);
    now = 104;
    require(run("clock.sync", empty).at("minute") == 362);
    now = 105;
    require(run("clock.pause", {{"paused", true}}).at("remainderSeconds") == 1);
    state = Json::parse(state.dump());
    now = 205;
    require(run("clock.sync", empty).at("minute") == 362);
    denied("CLOCK_PAUSED", "clock.set", {{"minute", 700}});
    rules["navigation"]["allowPause"] = false;
    require(!run("clock.pause", {{"paused", false}}).at("paused"));
    denied("CLOCK_LOCKED", "clock.pause", {{"paused", true}});
    now = 206;
    require(run("clock.sync", empty).at("minute") == 363);
    require(!run("clock.set", {{"minute", 1080}}).at("isDay"));
    require(run("clock.set", {{"minute", 5}, {"extraDays", 1}}).at("day") == 2);
    denied("TIME_ADVANCE_LIMIT", "clock.set", {{"minute", 6}, {"extraDays", 2}});
    denied("OUT_OF_RANGE", "clock.set", {{"minute", 0}, {"extraDays", 8}});
    denied("INVALID_FIELDS", "clock.sync", {{"now", 9999}});
    denied("INVALID_CLOCK", "clock.pause", {{"paused", 1}});
    now = 205;
    denied("CLOCK_ROLLBACK", "clock.sync", empty);
    now = INT64_MAX;
    denied("INVALID_TIME", "clock.sync", empty);

    now = 206;
    rules.update(example("world.json"));
    rules["navigation"]["lockedQuests"] = Json::array({1});
    navigation::validate(rules);
    state["world"]["quests"]["1"] = {{"startedAt", 102}};
    denied("CLOCK_LOCKED", "clock.set", {{"minute", 8}});
    state["world"]["quests"]["1"]["completedAt"] = 205;
    require(run("clock.set", {{"minute", 8}}).at("minute") == 8);
    state["navigation"]["day"] = INT32_MAX;
    denied("CLOCK_LIMIT", "clock.set", {{"minute", 0}});
    state["navigation"]["updatedAt"] = UINT64_MAX;
    denied("INVALID_NUMBER", "clock.sync", empty);
}

std::int64_t distance_squared(const Json& a, const Json& b) {
    std::int64_t sum = 0;
    for (int i = 0; i < 3; ++i) {
        const auto d = number(a.at(i), -1000000) - number(b.at(i), -1000000);
        sum += d * d;
    }
    return sum;
}

void routes() {
    auto maps = example("scenes.json");
    const Json start = {0, 4, 8};
    Json state{{"scene", {{"sceneId", 1}, {"position", start}}}};
    auto plan = [&](const Json& destination) { return navigation::path(state, maps, 1, destination); };
    require(plan(start).empty());
    require(plan({1, 5, 9}) == Json::array({Json::array({1, 5, 9})}));
    reject("OUTSIDE_SCENE", [&] { plan({0, 1, 24}); });
    reject("INVALID_NUMBER", [&] { plan({0, 0, UINT64_MAX}); });
    reject("INVALID_POSITION", [&] { plan({1, 2}); });
    reject("NO_ACTIVE_SCENE", [&] { navigation::path(state, maps, 2, start); });
    // Opposite arcs on an offset sphere. Outward-first axis order would leave the scene.
    const Json origin = {1, 2, 3};
    auto& scene = maps["scenes"]["1"];
    scene["spawn"] = origin;
    scene["radius"] = 8;
    scene["maxStep"] = 3;
    for (const auto& from : {Json{1, 10, 3}, Json{-7, 2, 3}, Json{1, 2, -5}, Json{6, 5, 6}}) {
        state["scene"]["position"] = from;
        for (const auto& target : {Json{9, 2, 3}, Json{1, -6, 3}, Json{1, 2, 11}, Json{-4, -3, 0}}) {
            auto previous = from;
            const auto before = state;
            const auto route = plan(target);
            for (const auto& next : route) {
                require(distance_squared(previous, next) <= 9 && distance_squared(origin, next) <= 64);
                previous = next;
            }
            require(previous == target && state == before);
        }
    }
    state["scene"]["position"] = origin;
    scene["radius"] = 1000000;
    scene["maxStep"] = 1;
    require(plan({257, 2, 3}).size() == 256);
    reject("PATH_TOO_LONG", [&] { plan({258, 2, 3}); });
}
void obstacles() {
    auto maps = example("scenes.json");
    auto& scene = maps.at("scenes").at("2");
    const Json start = {0, 4, 0}, goal = {-4, 4, 0};
    Json state{{"scene", {{"sceneId", 2}, {"position", start}}}};
    auto plan = [&](const Json& destination) { return navigation::path(state, maps, 2, destination); };
    require(plan(start).empty());
    require(plan({1, 4, 0}) == Json::array({Json::array({1, 4, 0})}));
    reject("SCENE_OBSTRUCTED", [&] { plan({-2, 4, 0}); });
    const auto route = plan(goal);
    require(route.size() >= 3 && route.back() == goal && plan(goal) == route);
    auto previous = start;
    for (const auto& next : route) {
        require(distance_squared(next, previous) <= 16 && distance_squared(next, start) <= 64);
        if (next[0] != previous[0] && next[0] <= -2 && previous[0] >= -3)
            require(next[1] < 2 || next[1] > 6 || next[2] < -2 || next[2] > 2);
        previous = next;
    }
    require(state.at("scene").at("position") == start);
    auto& boxes = scene["obstacles"];
    boxes = Json::parse(R"([{"min":[-2,-4,-8],"max":[-2,12,8]}])");
    reject("NO_PATH", [&] { plan(goal); });
    boxes = Json::parse(R"([{"min":[-2,-4,-8],"max":[-2,12,0]},
                            {"min":[-2,-4,2],"max":[-2,12,8]}])");
    const auto through_gap = plan(goal);
    require(through_gap.back() == goal);
    previous = start;
    for (const auto& next : through_gap) {
        require(distance_squared(next, previous) <= 16);
        if (next[0] <= -2 && previous[0] >= -2) require(next[2] == 1 && previous[2] == 1);
        previous = next;
    }
    std::swap(boxes[0], boxes[1]);
    require(plan(goal) == through_gap);

    // A sealed wall plus many reachable coordinates forces the expansion cap
    // without requiring a huge allocation proportional to the scene volume.
    scene["radius"] = 1000;
    boxes = Json::parse(R"([{"min":[-2,-1000,-1000],"max":[-2,1000,1000]}])");
    for (int i = 2; i <= 50; i += 3) {
        const Json point = {i, i + 4, i};
        boxes.push_back({{"min", point}, {"max", point}});
    }
    reject("PATH_SEARCH_LIMIT", [&] { plan(goal); });
    boxes = Json::parse(R"([{"min":[-1000000,-1,0],"max":[-999999,0,1]}])");
    scene["radius"] = 1000000;
    scene["maxStep"] = 1;
    reject("PATH_TOO_LONG", [&] { plan({500000, 4, 0}); });
}
} // namespace

int main() {
    clocks();
    routes();
    obstacles();
}
