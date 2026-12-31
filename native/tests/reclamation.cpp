#include "example_rules.hpp"
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/reclamation.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"gear.json", "reclamation.json"});
    domain::gear::validate(rules);
    domain::equipment::validate(rules);
    domain::reclamation::validate(rules);
    domain::reclamation::validate(empty);
    require(domain::reclamation::catalog(rules) == rules.at("reclamation"));
    auto invalid = [&](const char* path, const Json& value, string_view code) {
        auto bad = rules;
        bad["reclamation"][Json::json_pointer(path)] = value;
        try {
            domain::reclamation::validate(bad);
            require(false);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
        }
    };
    invalid("/recipes/501", rules.at("reclamation").at("recipes").at("601"), "INVALID_RECLAMATION_RECIPE");
    invalid("/recipes/601/value", 3, "OUT_OF_RANGE");
    invalid("/threshold", 0, "OUT_OF_RANGE");
    invalid("/dustCost", empty, "INVALID_ITEMS");
    invalid("/daily/transfer", 0, "OUT_OF_RANGE");

    auto state = Json::parse(R"({"world":{"avatars":{"7":{},"8":{}}},"inventory":{"101":40}})");
    std::int64_t now = 500;
    const Json offer{{"scheduleId", 91}, {"items", {{"101", 3}}}};
    const Json buy{{"scheduleId", 91}, {"configId", 601}, {"slot", 3}, {"main", 81}, {"append", Json::array({82})}};
    const Json dust{{"id", 1}, {"append", Json::array({83})}}, accept{{"id", 1}, {"useNew", true}};
    const Json single{{"ids", Json::array({1})}}, pair{{"ids", Json::array({1, 2})}};
    const Json offer_ids{{"scheduleId", 91}, {"ids", Json::array({1})}};
    auto run = [&](string_view action, const Json& args) {
        require(domain::reclamation::apply(state, action, args, rules, now, false));
    };
    auto denied = [&](string_view action, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(action, args);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
            require(state == before, at);
            return;
        }
        require(false, at);
    };
    auto data = [&]() -> const Json& { return state.at("reclamation"); };
    auto items = [&]() -> const Json& { return state.at("equipment").at("items"); };
    require(!domain::reclamation::apply(state, "gear.favorite", empty, rules, now, false));
    denied("reclamation.purchase", buy, "INSUFFICIENT_CREDIT");
    denied("reclamation.offer", {{"items", {{"101", 1}}}, {"scheduleId", 91}}, "EQUIPMENT_COST_MISMATCH");
    denied("reclamation.offer", {{"scheduleId", 90}, {"ids", {1}}}, "RECLAMATION_SCHEDULE");
    denied("reclamation.offer", {{"scheduleId", 91}, {"ids", {1}}, {"items", {{"101", 3}}}}, "INVALID_FIELDS");
    run("reclamation.offer", offer);
    require(data().at("credit") == 3 && state.at("inventory").at("101") == 37);
    rules["reclamation"]["creditLimit"] = 3;
    denied("reclamation.offer", offer, "RECLAMATION_CREDIT_LIMIT");
    rules["reclamation"]["creditLimit"] = 30;
    auto custom = buy;
    custom["main"] = 82;
    denied("reclamation.purchase", custom, "INVALID_RECLAMATION_PROPS");
    custom["append"] = Json::array({84});
    denied("reclamation.purchase", custom, "INVALID_RECLAMATION_PROPS");
    custom["append"] = Json::array({83});
    auto weapon = custom;
    weapon["configId"] = 501;
    denied("reclamation.purchase", weapon, "UNKNOWN_RECLAMATION_RECIPE");
    run("reclamation.purchase", buy);
    require(items().at("1").at("level") == 1 && state.at("inventory").at("101") == 36 && data().at("credit") == 0);
    run("reclamation.offer", offer);
    rules["equipment"]["capacity"] = 1;
    denied("reclamation.purchase", custom, "EQUIPMENT_FULL");
    rules["equipment"]["capacity"] = 1024;
    run("reclamation.purchase", custom);
    const auto initial = state;
    denied("reclamation.transfer", {{"ids", Json::array({1, 1})}}, "DUPLICATE_ID");
    state["equipment"]["items"]["2"]["locked"] = true;
    denied("reclamation.transfer", pair, "EQUIPMENT_LOCKED");
    state = initial;
    state["equipment"]["items"]["1"]["avatarId"] = 7;
    denied("reclamation.offer", offer_ids, "EQUIPMENT_IN_USE");
    state = initial;
    state["gear"]["items"]["1"]["favorite"] = true;
    denied("reclamation.dust", dust, "EQUIPMENT_FAVORITE");
    state = initial;
    state["presets"]["loadouts"]["7"]["1"]["items"]["1"] = {{"itemId", 601}, {"slot", 3}};
    denied("reclamation.transfer", single, "EQUIPMENT_REFERENCED");
    state = initial;
    state["equipment"]["items"]["1"]["level"] = 2;
    state["gear"]["items"]["1"]["promotion"] = 1;
    run("reclamation.offer", offer_ids);
    require(data().at("credit") == 2 && !items().contains("1") && !data().at("items").contains("1"));
    require(state.at("gear").at("items").empty() && state.at("inventory") == initial.at("inventory"));
    denied("reclamation.offer", offer_ids, "EQUIPMENT_NOT_FOUND");
    state = initial;
    run("reclamation.dust", dust);
    require(data().at("pending").at("append") == Json::array({83}) && data().at("items").at("1").at("append") == Json::array({82}));
    denied("reclamation.dust", dust, "RECLAMATION_PENDING");
    denied("reclamation.transfer", single, "RECLAMATION_PENDING");
    denied("reclamation.select", {{"id", 2}, {"useNew", true}}, "RECLAMATION_NOT_PENDING");
    state["equipment"]["items"]["1"]["locked"] = true;
    denied("reclamation.select", accept, "EQUIPMENT_LOCKED");
    run("reclamation.select", {{"id", 1}, {"useNew", false}});
    require(!data().contains("pending") && state.at("inventory").at("101") == 31);
    state["equipment"]["items"]["1"]["locked"] = false;
    run("reclamation.dust", dust);
    state = Json::parse(state.dump());
    run("reclamation.select", accept);
    denied("reclamation.select", accept, "RECLAMATION_NOT_PENDING");
    denied("reclamation.dust", dust, "RECLAMATION_UNCHANGED");
    require(data().at("items").at("1").at("append") == Json::array({83}));
    denied("reclamation.equip", {{"avatarId", 99}}, "AVATAR_NOT_OWNED");
    state["equipment"]["items"]["2"]["level"] = 2;
    const auto before = state;
    const auto result = domain::reclamation::recommend(state, rules, 7);
    require(state == before && result.size() == 1 && result.front().at("id") == 2);
    require(result.front().at("weights").front().at("permillage") == 667);
    run("reclamation.equip", {{"avatarId", 7}});
    require(items().at("2").at("avatarId") == 7 && domain::reclamation::recommend(state, rules, 8).front().at("id") == 1);
    const auto filter = Json::parse(R"({"avatarId":7,"sets":[41],"slots":[{"slot":3,"main":81,"affixes":[83]}]})");
    require(domain::gear::apply(state, "gear.filter", filter, rules, now, false));
    run("reclamation.equip", {{"avatarId", 7}});
    require(items().at("1").at("avatarId") == 7 && items().at("2").at("avatarId") == 0);
    state = initial;
    rules["economy"]["slots"] = 2;
    denied("reclamation.transfer", pair, "INVENTORY_FULL");
    rules.erase("economy");
    run("reclamation.transfer", single);
    require(data().at("exp") == 2 && state.at("inventory").at("102") == 2 && !items().contains("1"));
    run("reclamation.transfer", {{"ids", Json::array({2})}});
    require(data().at("exp") == 0 && state.at("inventory").at("102") == 4 && state.at("inventory").at("109") == 1);
    require(data().at("lastTransfer").at("oldExp") == 2 && data().at("items").empty());
    denied("reclamation.transfer", single, "EQUIPMENT_NOT_FOUND");
    rules["reclamation"]["daily"]["offer"] = 2;
    denied("reclamation.offer", offer, "RECLAMATION_LIMIT");
    now = 72000;
    run("reclamation.offer", offer);
    run("reclamation.purchase", buy);
    require(items().contains("3") && data().at("daily").at("offer") == 1);
    --now;
    denied("reclamation.offer", offer, "CLOCK_ROLLBACK");
    ++now;
    require(domain::equipment::apply(state, "equipment.salvage", {{"id", 3}}, rules, now, false));
    domain::reclamation::after(state, "equipment.salvage", rules, now);
    require(items().empty() && data().at("items").empty());
}
