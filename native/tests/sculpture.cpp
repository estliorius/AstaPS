#include "example_rules.hpp"
#include <io/xiaohua/domain/sculpture.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace art = domain::sculpture;

namespace {
constexpr auto choose = "sculpture.select", build = "sculpture.build", like = "sculpture.like", erase = "sculpture.remove";
const Json east{{"modelId", 961}, {"layerId", 91}, {"position", {2, 0, -1}}, {"iconId", 1}, {"direction", 90}};
Json choice(int model, bool replace = false) {
    return {{"type", 96}, {"modelId", model}, {"autoReplace", replace}};
}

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
    auto rules = examples({"scenes.json", "devices.json", "facilities.json", "transit.json", "sculpture.json"});
    rules["sculpture"]["dailyLimit"] = 2;
    art::validate(rules);
    art::validate(empty);
    require(art::catalog(rules) == rules.at("sculpture") && art::catalog(empty).empty());
    auto invalid = [&](auto change, string_view code) {
        auto bad = rules;
        change(bad.at("sculpture"));
        denied(code, [&] { art::validate(bad); });
    };
    invalid([](Json& c) { c["models"]["961"]["cost"] = empty; }, "INVALID_ITEMS");
    invalid([](Json& c) { c["models"]["961"]["requiresBuild"] = 962; }, "SCULPTURE_CYCLE");
    invalid([](Json& c) { c["models"]["962"]["requiresBuild"] = 12; }, "UNKNOWN_MODEL");
    invalid([](Json& c) { c["models"]["961"]["icons"] = {1, 1}; }, "INVALID_SCULPTURE");
    invalid([](Json& c) { c["sites"]["9612"]["layerId"] = 999; }, "SCULPTURE_LAYER");
    invalid([](Json& c) { c["sites"]["9611"]["position"] = {1, 0, 0}; }, "SCULPTURE_SITE");
    invalid([](Json& c) { c["sites"]["9611"]["position"] = {0, 0, 2}; }, "SCULPTURE_SITE");
    invalid([](Json& c) { c["sites"]["9612"]["position"] = {2, 0, -1}; }, "SCULPTURE_SITE");
    Json state{{"inventory", {{"101", 9}}}};
    domain::Signals signals;
    auto run = [&](string_view action, const Json& args, std::int64_t now) {
        require(art::apply(state, action, args, rules, now, false, signals));
    };
    auto reject = [&](string_view action, const Json& args, std::int64_t now, string_view code) {
        const auto before = state;
        const auto count = signals.size();
        denied(code, [&] { run(action, args, now); });
        require(state == before && signals.size() == count);
    };
    require(!art::apply(state, "scene.enter", empty, rules, 0, false, signals));
    denied("SCULPTURE_DISABLED", [&] { art::apply(state, build, east, empty, 1, false, signals); });
    denied("PLAYER_ONLY", [&] { art::apply(state, build, east, rules, 1, true, signals); });
    reject(choose, choice(961), 1, "WRONG_SCENE");
    state["scene"] = {{"sceneId", 1}, {"position", {0, 0, 0}}, {"lastAt", 1}};
    reject(choose, choice(961), 1, "SCULPTURE_LOCKED");
    state["scene"]["flags"]["101"] = true;
    reject(choose, choice(962), 1, "SCULPTURE_LOCKED");
    reject(build, east, 1, "SCULPTURE_NOT_SELECTED");
    run(choose, choice(961), 2);
    reject(choose, choice(961), 2, "SCULPTURE_UNCHANGED");
    auto bad = east;
    bad["iconId"] = 3;
    reject(build, bad, 2, "INVALID_SCULPTURE");
    bad = east;
    bad["direction"] = 89;
    reject(build, bad, 2, "INVALID_SCULPTURE");
    bad["cost"] = empty;
    reject(build, bad, 2, "INVALID_FIELDS");
    bad = east;
    bad["position"] = {2, 0, 1};
    reject(build, bad, 2, "SCULPTURE_SITE");
    state["scene"]["position"] = {-6, 0, 1};
    reject(build, east, 2, "ENTITY_TOO_FAR");
    auto west = east;
    west["position"] = {-2, 0, 1};
    state["devices"]["instances"]["602"] = {{"sceneId", 1}, {"kind", "barrier"}, {"enabled", true},
        {"expiresAt", 10}, {"definition", rules.at("devices").at("602")}};
    reject(build, west, 9, "SCENE_OBSTRUCTED");
    state["scene"]["position"] = {0, 0, 0};
    state["combat"]["active"] = empty;
    reject(build, east, 10, "BATTLE_IN_PROGRESS");
    state.erase("combat");
    state["facilities"]["chair"]["sitting"] = true;
    reject(build, east, 10, "FACILITY_OCCUPIED");
    state.erase("facilities");
    state["hazards"]["active"] = empty;
    reject(build, east, 10, "WATER_ACTIVE");
    state.erase("hazards");
    require(signals.empty() && art::visible(state, rules, 10).empty());

    run(build, east, 71999);
    require(state.at("inventory").at("101") == 8 && signals.size() == 1 && signals[0].id == 961 &&
            signals[0].type == build && signals[0].amount == 1);
    state = Json::parse(state.dump());
    const auto first = art::visible(state, rules, 71999).front();
    const Json pick{{"entityId", first.at("id")}};
    require(first.at("modelId") == 961 && first.at("direction") == 90);
    state["transit"] = {{"selected", {{"1", 92}}}, {"arrived", {{"812", 1}}}};
    require(art::visible(state, rules, 71999).empty());
    reject(like, pick, 71999, "SCULPTURE_LAYER");
    reject(build, west, 71999, "SCULPTURE_LAYER");
    state.erase("transit");
    run(like, pick, 71999);
    require(art::visible(state, rules, 71999).front().at("liked"));
    reject(like, pick, 71999, "SCULPTURE_LIKED");
    auto changed = east;
    changed["modelId"] = 962;
    changed["iconId"] = 3;
    changed["replaceId"] = first.at("id");
    run(choose, choice(962), 71999);
    reject(build, changed, 72000, "SCULPTURE_OCCUPIED");
    run(choose, choice(962, true), 72000);
    reject(build, changed, 72000, "SCULPTURE_COOLDOWN");
    bad = changed;
    bad["replaceId"] = 100;
    reject(build, bad, 72002, "SCULPTURE_STALE");
    state["inventory"]["101"] = 1;
    reject(build, changed, 72002, "INSUFFICIENT_ITEMS");
    state["inventory"]["101"] = 8;
    run(build, changed, 72002);
    const auto second = art::visible(state, rules, 72002).front();
    require(!second.at("liked").get<bool>() && second.at("id") != first.at("id"));
    require(signals.size() == 2 && signals.back().id == 962 && state.at("inventory").at("101") == 6);
    reject(like, pick, 72002, "UNKNOWN_SCULPTURE");
    reject(build, changed, 72005, "SCULPTURE_STALE");
    const Json remove{{"sceneId", 1}, {"entityId", second.at("id")}};
    reject(erase, remove, 72001, "CLOCK_ROLLBACK");
    run(erase, remove, 72002);
    require(state.at("inventory").at("101") == 6 && art::visible(state, rules, 72002).empty());
    reject(erase, remove, 72002, "UNKNOWN_SCULPTURE");
    changed.erase("replaceId");
    run(build, changed, 72005);
    require(signals.size() == 2 && state.at("inventory").at("101") == 4);
    rules["sculpture"]["version"] = 2;
    require(art::visible(state, rules, 72005).empty());
    reject(build, changed, 72005, "SCULPTURE_STALE");
    run(choose, choice(961), 72005);
    reject(build, east, 72006, "SCULPTURE_COOLDOWN");
    reject(build, east, 72008, "LIMIT_REACHED");
    run(build, west, 158400);
    require(signals.size() == 2 && state.at("inventory").at("101") == 3);
    require(state.at("sculpture").at("built").at("961") == 71999);
    rules["sculpture"]["version"] = 1;
    reject(choose, choice(962), 158403, "SCULPTURE_STALE");
}
