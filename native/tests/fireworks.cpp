#include "example_rules.hpp"
#include <io/xiaohua/domain/fireworks.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace fw = domain::fireworks;

namespace {
const Json first{{"effectId", 9511}, {"color", 1}, {"height", 1}, {"size", 1}};
const Json last{{"effectId", 9512}, {"color", 3}, {"height", 3}, {"size", 2}};
const Json show{{"schemeId", 951}, {"effectIds", {9511, 9512}}, {"repeat", 1}, {"interval", 2}};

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
    auto rules = examples({"scenes.json", "devices.json", "fireworks.json"});
    fw::validate(empty);
    fw::validate(rules);
    require(fw::catalog(empty).empty() && fw::catalog(rules) == rules.at("fireworks"));
    auto invalid = [&](auto change, string_view code) {
        auto bad = rules;
        change(bad.at("fireworks").at("schemes").at("951"));
        denied(code, [&] { fw::validate(bad); });
    };
    invalid([](Json& s) { s["cost"] = empty; }, "INVALID_ITEMS");
    invalid([](Json& s) { s["slots"][1]["effectId"] = 9511; }, "INVALID_EFFECT");
    invalid([](Json& s) { s["slots"][1]["heights"] = {1}; }, "FIREWORKS_PATTERN");
    invalid([](Json& s) { for (auto& slot : s["slots"]) slot["colors"] = {2}; }, "FIREWORKS_PATTERN");
    invalid([](Json& s) { s["position"] = {1, 0, 0}; }, "FIREWORKS_SITE_CONFLICT");
    invalid([](Json& s) { s["requiresFlag"] = 999; }, "UNKNOWN_SCENE_FLAG");
    invalid([](Json& s) { s["position"] = {25, 0, 0}; }, "OUTSIDE_SCENE");
    invalid([](Json& s) { s["cooldownSeconds"] = 0; }, "OUT_OF_RANGE");
    constexpr auto edit = "fireworks.reform", launch = "fireworks.launch";
    Json state{{"inventory", {{"101", 8}}}};
    domain::Signals signals;
    auto run = [&](string_view name, const Json& args, std::int64_t now) {
        require(fw::apply(state, name, args, rules, now, false, signals));
    };
    auto reject = [&](string_view name, const Json& args, std::int64_t now, string_view code) {
        const auto copy = state;
        const auto count = signals.size();
        denied(code, [&] { run(name, args, now); });
        require(state == copy && count == signals.size());
    };
    require(!fw::apply(state, "daily.claim", empty, rules, 1, false, signals));
    denied("FIREWORKS_DISABLED", [&] { fw::apply(state, edit, first, empty, 1, false, signals); });
    denied("PLAYER_ONLY", [&] { fw::apply(state, launch, show, rules, 1, true, signals); });
    reject(edit, first, 1, "WRONG_SCENE");
    state["scene"] = {{"sceneId", 1}, {"position", {0, 0, 0}}, {"lastAt", 1}};
    reject(edit, first, 1, "FIREWORKS_LOCKED");
    state["scene"]["flags"] = {{"101", true}};
    reject(launch, show, 1, "FIREWORKS_INCOMPLETE");
    state["scene"]["position"] = {3, 0, 0};
    reject(edit, first, 1, "ENTITY_TOO_FAR");
    state["scene"]["position"] = {-6, 0, 0};
    state["devices"]["instances"]["602"] = {{"sceneId", 1}, {"kind", "barrier"}, {"enabled", true},
        {"expiresAt", 20}, {"definition", rules.at("devices").at("602")}};
    reject(edit, first, 19, "SCENE_OBSTRUCTED");
    run(edit, first, 20);
    reject(edit, first, 21, "FIREWORKS_UNCHANGED");
    reject(launch, show, 21, "FIREWORKS_INCOMPLETE");
    state["scene"]["position"] = {0, 0, 0};
    auto forged = last;
    forged["size"] = 3;
    reject(edit, forged, 21, "INVALID_EFFECT");
    forged["items"] = {{"101", 99}};
    reject(edit, forged, 21, "INVALID_FIELDS");
    auto a = first, b = last;
    a["color"] = 2;
    b["color"] = 2;
    run(edit, a, 21);
    run(edit, b, 21);
    reject(launch, show, 22, "FIREWORKS_PATTERN");
    run(edit, first, 22);
    run(edit, last, 22);
    auto stale = show;
    stale["version"] = 2;
    reject(launch, stale, 22, "FIREWORKS_STALE");
    auto swapped = show;
    swapped["effectIds"] = {9512, 9511};
    reject(launch, swapped, 22, "FIREWORKS_ORDER");
    auto offer = show;
    offer["repeat"] = 3;
    reject(launch, offer, 22, "OUT_OF_RANGE");
    offer["repeat"] = 2;
    state["inventory"]["101"] = 1;
    reject(launch, offer, 22, "INSUFFICIENT_ITEMS");
    state["inventory"]["101"] = 8;
    state["combat"]["active"] = empty;
    reject(launch, offer, 22, "BATTLE_IN_PROGRESS");
    state.erase("combat");
    state["hazards"]["active"] = empty;
    reject(launch, offer, 22, "WATER_ACTIVE");
    state.erase("hazards");
    state["facilities"]["vehicle"]["aboard"] = true;
    reject(launch, offer, 22, "FACILITY_OCCUPIED");
    state.erase("facilities");
    require(signals.empty() && fw::visible(state, rules, 22).empty());

    run(launch, offer, 71990);
    require(signals.size() == 1 && signals.front().type == launch && signals.front().id == 951 && signals.front().amount == 1);
    require(state.at("inventory").at("101") == 6);
    state = Json::parse(state.dump());
    const auto saved = state;
    require(fw::visible(state, rules, 71990).at("frame") == first);
    require(fw::visible(state, rules, 71992).at("frame") == last);
    require(fw::visible(state, rules, 71994).at("frame") == first);
    require(fw::visible(state, rules, 71998).empty() && state == saved);
    reject(launch, offer, 71990, "FIREWORKS_ACTIVE");
    reject(edit, a, 71997, "FIREWORKS_ACTIVE");
    state["scene"]["sceneId"] = 2;
    require(fw::visible(state, rules, 71993).empty());
    reject(launch, show, 71993, "WRONG_SCENE");
    state["scene"]["sceneId"] = 1;
    reject(launch, show, 72000, "FIREWORKS_COOLDOWN");
    run(launch, show, 72013);
    reject(launch, show, 71989, "CLOCK_ROLLBACK");
    run(launch, show, 72032);
    run(launch, show, 72051);
    reject(launch, show, 72070, "LIMIT_REACHED");
    auto& spec = rules["fireworks"]["schemes"]["951"];
    spec["version"] = 2;
    require(fw::visible(state, rules, 72052).empty());
    reject(launch, show, 72070, "FIREWORKS_STALE");
    run(edit, first, 72070);
    run(edit, last, 72070);
    reject(launch, show, 72070, "LIMIT_REACHED");
    run(launch, show, 158400);
    const auto& record = state.at("fireworks").at("records").at("951");
    require(record.at("firstAt") == 71990 && record.at("total") == 5 && record.at("daily").at("count") == 1);
    require(state.at("inventory").at("101") == 2 && signals.size() == 1);
    spec["version"] = 1;
    reject(edit, a, 158430, "FIREWORKS_STALE");
}
