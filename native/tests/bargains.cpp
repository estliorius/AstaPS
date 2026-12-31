#include "example_rules.hpp"
#include <io/xiaohua/domain/bargains.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/scenes.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"scenes.json", "devices.json", "bargains.json"});
    domain::bargains::validate(empty);
    domain::scenes::validate(rules);
    domain::devices::validate(rules);
    domain::bargains::validate(rules);
    auto invalid = [&](const Json& changes, string_view code) {
        auto bad = rules;
        bad["bargains"]["81"].update(changes);
        try {
            domain::bargains::validate(bad);
            require(false);
        } catch (const domain::Error& e) {
            if (e.what() != code) throw;
        }
    };
    invalid({{"requiresBargain", 82}}, "BARGAIN_CYCLE");
    invalid({{"requiresBargain", 99}}, "UNKNOWN_BARGAIN");
    invalid({{"requiresFlag", 9999}}, "UNKNOWN_SCENE_FLAG");
    invalid({{"position", {-4, 0, 0}}}, "BARGAIN_SITE_CONFLICT");
    invalid({{"position", {1, 0, 0}}}, "BARGAIN_SITE_CONFLICT");
    invalid({{"position", {25, 0, 0}}}, "OUTSIDE_SCENE");
    invalid({{"range", 5}}, "OUT_OF_RANGE");
    invalid({{"reserve", 5}}, "OUT_OF_RANGE");
    invalid({{"currencyId", 42}}, "BARGAIN_INVALID_PAYMENT");
    invalid({{"seconds", 0}}, "OUT_OF_RANGE");
    invalid({{"attempts", 0}}, "OUT_OF_RANGE");

    const Json catalog{{"bargains", domain::bargains::catalog(rules)}, {"devices", domain::devices::catalog(rules)},
                       {"scenes", domain::scenes::catalog(rules)}};
    require(catalog.dump().find("reserve") == std::string::npos);
    auto state = Json::parse(R"({"inventory":{"101":12},"world":{"activeAvatarId":7,"avatars":{"7":{}}}})");
    domain::Signals signals;
    std::int64_t now = 100;
    auto run = [&](string_view action, const Json& args) {
        signals.clear();
        if (domain::bargains::apply(state, action, args, rules, now, false, signals)) return;
        if (domain::devices::apply(state, action, args, rules, now, false, signals)) return;
        const auto adjusted = domain::devices::overlay(state, rules, now);
        require(domain::scenes::apply(state, action, args, adjusted ? *adjusted : rules, now, false, signals));
    };
    auto offer = [&](int price, int id = 81) { run("bargains.offer", {{"bargainId", id}, {"price", price}}); };
    auto denied = [&](int price, string_view code, int id = 81, Json extra = empty,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        extra.update({{"bargainId", id}, {"price", price}});
        try {
            run("bargains.offer", extra);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
            require(state == before && signals.empty(), at);
            return;
        }
        require(false, at);
    };
    auto record = [&]() { return state.at("bargains").at("records").at("81"); };
    auto view = [&]() { return domain::bargains::available(state, catalog, now); };
    require(view().empty());
    denied(5, "WRONG_SCENE");
    run("scene.enter", {{"sceneId", 1}});
    const auto initial = state;
    require(view().size() == 1 && view().at(0).at("quote") == 7 && state == initial);
    denied(0, "OUT_OF_RANGE");
    denied(4, "UNKNOWN_BARGAIN", 99);
    denied(2, "BARGAIN_LOCKED", 82);
    denied(5, "INVALID_FIELDS", 81, {{"paid", 1}});
    denied(5, "BARGAIN_TERMS_CHANGED", 81, {{"version", 2}});
    denied(5, "INVALID_FIELDS", 81, {{"items", {{"109", 99}}}});
    state["combat"]["active"] = empty;
    denied(5, "BATTLE_IN_PROGRESS");
    state = initial;
    state["hazards"]["active"] = empty;
    denied(5, "WATER_ACTIVE");
    state = initial;
    state["facilities"]["chair"]["sitting"] = true;
    denied(5, "FACILITY_OCCUPIED");
    state = initial;
    state["inventory"]["101"] = 2;
    denied(4, "INSUFFICIENT_ITEMS");
    state = initial;
    rules["economy"]["slots"] = 2;
    denied(1, "INVENTORY_FULL");
    denied(5, "INVENTORY_FULL");
    rules.erase("economy");
    rules["scenes"]["1"]["obstacles"] = Json::parse(R"([{"min":[1,0,1],"max":[1,0,1]}])");
    denied(5, "SCENE_OBSTRUCTED");
    rules["scenes"]["1"].erase("obstacles");
    offer(1);
    require(record().at("round") == 1 && record().at("quote") == 6 && record().at("mood") == 66);
    require(state.at("inventory") == initial.at("inventory") && signals.empty());
    require(state.dump().find("reserve") == std::string::npos);
    state = Json::parse(state.dump());
    const auto pending = state;
    ++now;
    require(view().at(0).at("quote") == 6 && view().at(0).at("expiresAt") == 220 && state == pending);
    denied(1, "BARGAIN_RAISE_REQUIRED");
    rules["bargains"]["81"]["version"] = 2;
    denied(4, "BARGAIN_TERMS_CHANGED");
    rules["bargains"]["81"]["version"] = 1;
    rules["bargains"]["81"]["items"]["42"] = 4;
    denied(4, "BARGAIN_TERMS_CHANGED");
    rules["bargains"]["81"]["items"]["42"] = 3;
    offer(2);
    require(record().at("quote") == 5 && record().at("expiresAt") == 220);
    now = 100;
    denied(3, "CLOCK_ROLLBACK");
    now = 102;
    offer(3);
    require(record().at("status") == "cooldown" && record().at("mood") == 0 && record().at("readyAt") == 117);
    require(signals.empty() && view().empty() && state.at("inventory") == initial.at("inventory"));
    now = 116;
    denied(5, "BARGAIN_COOLDOWN");
    now = 117;
    offer(1);
    require(record().at("round") == 1 && record().at("expiresAt") == 237);
    now = 237;
    denied(5, "BARGAIN_COOLDOWN");
    now = 252;
    require(view().at(0).at("round") == 0 && view().at(0).at("quote") == 7);
    offer(4);
    require(record().at("paid") == 4 && state.at("inventory").at("101") == 8);
    state = pending;
    offer(INT32_MAX);
    require(record().at("status") == "complete" && record().at("paid") == 7);
    state = pending;
    now = 110;
    offer(100);
    require(record().at("paid") == 6 && record().at("completedAt") == now && record().at("currencyId") == 101);
    require(state.at("inventory") == Json({{"101", 6}, {"42", 3}, {"102", 2}}));
    require(signals.size() == 1 && signals.front().type == "bargain.complete" && signals.front().id == 81);
    rules["bargains"]["81"]["version"] = 2;
    denied(4, "BARGAIN_COMPLETED");
    denied(2, "BARGAIN_LOCKED", 82);
    run("scene.interact", {{"entityId", 11}});
    denied(2, "ENTITY_TOO_FAR", 82);
    run("devices.place", {{"deviceId", 602}});
    const auto handle = state.at("devices").at("instances").at("602").at("entityId");
    run("devices.set", {{"entityId", handle}, {"enabled", true}});
    run("scene.move", {{"position", {-2, 0, 0}}});
    require(view().empty());
    denied(2, "SCENE_OBSTRUCTED", 82);
    const auto frozen = state;
    now += 180;
    require(view().size() == 1 && view().at(0).at("bargainId") == 82 && state == frozen);
    offer(2, 82);
    require(signals.size() == 1 && signals.front().id == 82 && !state.at("inventory").contains("102"));
    require(state.at("inventory").at("109") == 2 && state.at("inventory").at("103") == 1);
    require(view().empty() && state.dump().find("reserve") == std::string::npos);
    denied(2, "BARGAIN_COMPLETED", 82);
}
