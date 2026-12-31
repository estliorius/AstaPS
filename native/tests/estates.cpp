#include "example_rules.hpp"
#include <io/xiaohua/domain/estates.hpp>
#include <io/xiaohua/domain/housing.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"estates.json", "housing.json"});
    domain::housing::validate(rules);
    domain::estates::validate(rules);
    domain::estates::validate(empty);
    require(domain::estates::catalog(rules) == rules.at("estates"));
    auto invalid = [&](const char* path, const Json& value, string_view code) {
        auto bad = rules;
        bad["estates"][Json::json_pointer(path)] = value;
        try {
            domain::estates::validate(bad);
            require(false);
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
        }
    };
    invalid("/defaultModuleId", 99, "UNKNOWN_HOME_MODULE");
    invalid("/modules/1/requiresComfort", 1, "HOME_MODULE_LOCKED");
    invalid("/modules/2/requiresVisit", 3, "HOME_MODULE_CYCLE");
    invalid("/modules/2/safe", {1, 1, 1}, "OUT_OF_RANGE");
    invalid("/modules/2/door", {1, 0, 9}, "INVALID_HOME_POINT");
    invalid("/modules/3/roomSceneId", 301, "UNKNOWN_HOME_SCENE");
    invalid("/modules/3/roomSceneId", 311, "UNKNOWN_HOME_SCENE");

    auto state = Json::parse(R"({"inventory":{"42":5},"scene":{"sceneId":1,"position":[1,0,2]}})");
    std::int64_t now = 100;
    bool legacy = true;
    auto run = [&](string_view action, const Json& args = empty) {
        auto next = state;
        if (action.starts_with("home.")) require(domain::housing::apply(next, action, args, rules, now, false));
        else {
            require(domain::estates::apply(next, action, args, rules, now, false));
        }
        if (!legacy) domain::estates::after(next, action, rules, now);
        state.swap(next);
    };
    auto denied = [&](string_view action, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            if (action.starts_with("estates.")) domain::estates::apply(state, action, args, rules, now, false);
            else run(action, args);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
            require(state == before, at);
            return;
        }
        require(false, at);
    };
    const Json first{{"moduleId", 1}}, second{{"moduleId", 2}}, third{{"moduleId", 3}};
    const Json door{{"target", "door"}}, visit{{"indoor", true}}, leave{{"indoor", false}};
    const Json same{{"sceneId", 301}}, start{{"enabled", true}}, stop{{"enabled", false}};
    const Json bench{{"x", 0}, {"z", 0}, {"rotation", 0}, {"furnitureId", 801}};
    const Json lamp{{"x", 3}, {"z", 2}, {"rotation", 90}, {"furnitureId", 802}};
    const Json job{{"slotId", 1}, {"furnitureId", 802}};
    auto edit = [&] { run("home.edit", start); run("home.editReady"); };
    auto place = [&](const Json& layout) { run("home.arrange", {{"placements", layout}}); };
    auto home = [&]() -> const Json& { return state.at("housing"); };
    auto data = [&]() -> const Json& { return state.at("estates"); };
    denied("estates.init", empty, "HOME_REQUIRED");
    run("home.enter");
    denied("estates.choose", second, "HOME_COMFORT_REQUIRED");
    run("home.make", {{"furnitureId", 801}});
    now += 5;
    run("home.take", {{"slotId", 1}, {"furnitureId", 801}});
    edit();
    place(Json::array({bench}));
    run("home.blueprint.save", {{"slotId", 1}});
    run("home.edit", stop);
    const auto old = state;
    legacy = false;
    run("estates.init");
    require(home() == old.at("housing") && data().at("moduleId") == 1);
    require(data().at("location").at("position") == Json::array({1, 0, 0}));
    denied("estates.seen", {{"moduleIds", Json::array({1, 2})}}, "HOME_MODULE_LOCKED");
    denied("estates.seen", {{"moduleIds", Json::array({1, 1})}}, "DUPLICATE_ID");
    denied("estates.choose", second, "HOME_VISIT_REQUIRED");
    denied("estates.change", second, "HOME_MODULE_LOCKED");
    denied("estates.change", first, "HOME_MODULE_ACTIVE");
    denied("estates.change", {{"moduleId", 9}}, "UNKNOWN_HOME_MODULE");
    denied("estates.transfer", {{"target", "door"}, {"position", {2, 0, 1}}}, "INVALID_FIELDS");
    denied("estates.transfer", {{"target", "furniture"}, {"guid", 2}}, "UNKNOWN_HOME_POINT");
    denied("estates.jump", visit, "HOME_DOOR_REQUIRED");
    denied("estates.jump", leave, "HOME_ROOM_REQUIRED");
    run("estates.transfer", {{"target", "furniture"}, {"guid", 1}});
    require(data().at("location").at("position") != Json::array({0, 0, 0}));
    run("estates.transfer", door);
    rules["estates"]["modules"]["1"]["door"] = {4, 0, 4};
    denied("estates.jump", visit, "HOME_DOOR_REQUIRED");
    rules["estates"]["modules"]["1"]["door"] = {5, 0, 4};
    run("estates.jump", visit);
    require(data().at("location").at("sceneId") == 311 && data().at("visited").contains("1"));
    denied("home.edit", start, "HOME_ROOM_ACTIVE");
    run("estates.choose", second);
    denied("estates.choose", second, "HOME_MODULE_UNLOCKED");
    denied("estates.change", second, "HOME_ROOM_ACTIVE");
    run("estates.jump", leave);
    run("estates.seen", {{"moduleIds", Json::array({1, 2})}});
    now = 134;
    run("home.make", {{"furnitureId", 802}});
    state["residents"]["active"] = {{"expiresAt", 135}};
    state["residents"]["pending"]["91"] = {{"rewards", {{"101", 2}}}};
    const auto residents = state.at("residents");
    denied("estates.change", second, "RESIDENT_EVENT_ACTIVE");
    denied("estates.jump", visit, "RESIDENT_EVENT_ACTIVE");
    now = 135;
    run("estates.change", second);
    require(home().at("coins") == 1 && home().at("income") == 0 && home().at("intervalStartedAt") == 135);
    require(home().at("placements").empty() && home().at("furniture") == old.at("housing").at("furniture"));
    require(home().at("blueprints") == old.at("housing").at("blueprints"));
    require(state.at("residents") == residents && data().at("layouts").at("1").at("placements") == Json::array({bench}));
    denied("home.take", job, "FURNITURE_NOT_READY");
    now = 145;
    run("home.take", job);
    edit();
    denied("estates.change", first, "HOME_EDIT_ACTIVE");
    place(Json::array({lamp, bench}));
    denied("estates.noChange", same, "HOME_LAYOUT_CHANGED");
    run("home.edit", stop);
    require(home().at("bestComfort") == 7 && home().at("income") == 3);
    now = 174;
    run("estates.change", first);
    require(home().at("coins") == 1 && home().at("income") == 1 && home().at("placements") == Json::array({bench}));
    now = 204;
    const auto saved = state;
    state["housing"]["furniture"].erase("802");
    denied("estates.change", second, "FURNITURE_NOT_OWNED");
    state = Json::parse(saved.dump());
    run("estates.change", second);
    require(home().at("coins") == 2 && home().at("income") == 3 && home().at("placements") == Json::array({lamp, bench}));
    require(home().at("furniture") == Json({{"801", 1}, {"802", 1}}) && !data().at("layouts").contains("2"));
    run("home.reward", {{"level", 1}});
    now = 234;
    run("estates.change", first);
    run("estates.change", second);
    require(home().at("coins") == 5 && state.at("scene") == old.at("scene"));
    denied("home.reward", {{"level", 1}}, "REWARD_ALREADY_CLAIMED");
    run("home.collect");
    require(state.at("inventory").at("810") == 5);
    denied("home.collect", empty, "NO_HOME_COINS");
    edit();
    denied("estates.noChange", {{"sceneId", 311}}, "UNKNOWN_HOME_SCENE");
    run("estates.noChange", same);
    require(home().at("mode") == "view" && !data().contains("baseline"));
    denied("estates.noChange", same, "HOME_EDIT_REQUIRED");
    run("estates.transfer", door);
    run("estates.jump", visit);
    run("estates.choose", third);
    domain::estates::after(state, "scene.enter", rules, now);
    require(!data().contains("location"));
    run("estates.change", third);
    require(home().at("placements").empty() && home().at("income") == 0);
    state["combat"]["active"] = empty;
    denied("estates.init", empty, "BATTLE_IN_PROGRESS");
    state.erase("combat");
    --now;
    denied("estates.init", empty, "CLOCK_ROLLBACK");
}
