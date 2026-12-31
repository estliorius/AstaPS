#include "example_rules.hpp"
#include <io/xiaohua/domain/presets.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/gear.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"gear.json", "combat.json"});
    domain::equipment::validate(rules);
    domain::gear::validate(rules);
    Json state = Json::parse(R"({"profile":{"level":1},"inventory":{"101":50},"world":{"avatars":{"7":{},"8":{}}}})");
    auto run = [&](string_view name, const Json& args = empty) {
        if (domain::presets::apply(state, name, args, rules, 42, false)) return;
        if (domain::equipment::apply(state, name, args, rules, 42, name == "equipment.grant")) return;
        require(domain::gear::apply(state, name, args, rules, 42, false));
    };
    auto denied = [&](string_view name, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        auto before = state;
        try {
            run(name, args);
        } catch (const domain::Error& e) {
            if (code != e.what()) throw;
            require(before == state, at);
            return;
        }
        require(false, at);
    };
    const Json key{{"avatarId", 7}, {"index", 1}};
    const Json saved{{"avatarId", 7}, {"index", 1}, {"name", "先锋"}, {"ids", {1, 3}}};
    denied("presets.protect", empty, "NO_LOCK_POLICY");
    denied("presets.use", key, "UNKNOWN_LOADOUT");
    for (int type : {501, 502, 503, 601, 602, 501, 501}) run("equipment.grant", {{"itemId", type}});
    run("equipment.equip", {{"id", 1}, {"avatarId", 8}});
    run("equipment.equip", {{"id", 2}, {"avatarId", 7}});
    run("equipment.lock", {{"id", 1}, {"locked", true}});
    auto before = state.at("equipment");
    run("presets.save", saved);
    require(before == state.at("equipment"));
    auto bad = saved;
    bad["ids"] = {1, 2};
    denied("presets.save", bad, "DUPLICATE_EQUIPMENT_SLOT");
    bad["ids"] = {1, 99};
    denied("presets.save", bad, "EQUIPMENT_NOT_FOUND");
    bad["avatarId"] = 77;
    denied("presets.save", bad, "AVATAR_NOT_OWNED");
    bad = saved;
    bad["name"] = " ";
    denied("presets.save", bad, "EMPTY_TEXT");
    rules["equipment"]["types"]["503"]["slot"] = 9;
    denied("presets.use", key, "EQUIPMENT_SLOT_CHANGED");
    rules["equipment"]["types"]["503"]["slot"] = 2;
    run("presets.save", {{"avatarId", 7}, {"index", 2}, {"name", "原装"}});
    require(state.at("presets").at("loadouts").at("7").at("2").at("ids") == Json::array({2}));

    run("equipment.enhance", {{"id", 1}});
    domain::Signals signals;
    require(domain::combat::apply(state, "combat.start", {{"encounterId", 1}, {"avatarId", 7}}, rules, 42, false, signals));
    const auto combat = state.at("combat");
    auto previous = domain::combat::party_member(state, 7, 7);
    run("presets.use", key);
    require(state.at("combat") == combat);
    require(domain::combat::party_member(state, 7, 7).at("attack") == domain::number(previous.at("attack")) + 2);
    auto item = [&](int id) -> const Json& { return state.at("equipment").at("items").at(std::to_string(id)); };
    require(item(1).at("locked") == true && item(1).at("avatarId") == 7);
    require(item(2).at("avatarId") == 8 && item(3).at("avatarId") == 7);

    auto stale = saved;
    stale["ids"] = {2, 4};
    run("presets.save", stale);
    run("equipment.salvage", {{"id", 4}});
    run("equipment.grant", {{"itemId", 601}});
    denied("presets.use", key, "STALE_LOADOUT");
    run("presets.delete", key);
    denied("presets.delete", key, "UNKNOWN_LOADOUT");
    require(item(1).at("locked") == true);
    stale["ids"] = {6};
    run("presets.save", stale);
    run("presets.option", {{"optionId", 3}, {"enabled", true}});
    run("presets.filter", {{"slots", {{"1", 1}}}});
    run("presets.protect");
    require(item(6).at("locked") == true && item(2).at("locked") == false);
    denied("gear.refine", {{"id", 7}, {"copies", {6}}}, "EQUIPMENT_LOCKED");
    run("presets.delete", key);
    run("presets.option", {{"optionId", 3}, {"enabled", false}});
    denied("equipment.salvage", {{"id", 6}}, "EQUIPMENT_LOCKED");

    run("gear.favorite", {{"id", 5}, {"favorite", true}});
    run("presets.option", {{"optionId", 4}, {"enabled", true}});
    run("presets.default", {{"setId", 41}, {"enabled", false}});
    denied("presets.protect", empty, "NO_LOCK_MATCH");
    auto custom = Json::parse(R"({"setId":41,"index":1,"main":[{"slot":3,"properties":[81]}],
                                 "append":[{"slot":3,"required":[82],"optional":[83],"minimum":1}]})");
    run("presets.scheme", custom);
    custom["main"][0]["properties"] = {81, 82};
    denied("presets.scheme", custom, "INVALID_LOCK_SCHEME");
    run("presets.protect");
    require(item(8).at("locked") == true && item(5).at("locked") == false);
    run("presets.scheme.delete", {{"setId", 41}, {"index", 1}});
    run("presets.default", {{"setId", 41}, {"enabled", true}});
    run("presets.filter", {{"slots", {{"4", 3}}}});
    denied("presets.protect", empty, "NO_LOCK_MATCH");
    run("presets.filter", {{"slots", empty}});
    run("presets.protect");
    require(item(5).at("locked") == true);
    run("equipment.enhance", {{"id", 7}});
    run("presets.option", {{"optionId", 2}, {"enabled", true}});
    run("presets.option", {{"optionId", 1}, {"enabled", true}});
    state["gear"]["items"]["7"]["promotion"] = 0;
    denied("presets.protect", empty, "OUT_OF_RANGE");
    state["gear"]["items"].erase("7");
    run("presets.protect");
    require(item(2).at("locked") == true && item(3).at("locked") == true && item(7).at("locked") == true);
    denied("presets.protect", empty, "NO_LOCK_MATCH");
}
