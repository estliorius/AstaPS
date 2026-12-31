#include <io/xiaohua/domain/equipment.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace io::xiaohua::domain;

namespace {

[[noreturn]] void fail(const char* condition, int line) {
    std::cerr << "equipment.cpp:" << line << ": check failed: " << condition << '\n';
    std::abort();
}

#define CHECK(condition) do { if (!(condition)) fail(#condition, __LINE__); } while (false)

void reject(auto operation, std::string_view code = {}) {
    try {
        operation();
    } catch (const Error& error) {
        if (!code.empty() && code != error.what()) {
            std::cerr << "Expected " << code << ", got " << error.what() << '\n';
            fail("unexpected error", __LINE__);
        }
        return;
    }
    fail("expected rejection", __LINE__);
}

Json example() {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream file(root / "examples" / "equipment.json");
    CHECK(file.good());
    auto rules = Json::parse(file);
    equipment::validate(rules);
    return rules;
}

const Json first = {{"id", 1}};
const Json second = {{"id", 2}};
const Json target = {{"id", 1}, {"avatarId", 7}};
const Json standard = {{"itemId", 501}};

struct Player {
    Json rules = example();
    Json state = {{"inventory", Json::object()},
                  {"world", {{"avatars", {{"7", {{"obtainedAt", 1}}}, {"8", {{"obtainedAt", 1}}}}}}}};

    Json& equipment_state() { return state.at("equipment"); }
    Json& items() { return equipment_state().at("items"); }
    Json& item(int id) { return items().at(std::to_string(id)); }
    Json& inventory() { return state.at("inventory"); }
    Json& types() { return rules.at("equipment").at("types"); }

    void act(std::string_view action, const Json& args, bool admin = false) {
        CHECK(equipment::apply(state, action, args, rules, 100, admin));
    }

    void grant(int item_id = 501) { act("equipment.grant", {{"itemId", item_id}}, true); }

    void denied(std::string_view action, const Json& args, std::string_view code = {}, bool admin = false) {
        const auto before = state;
        reject([&] { act(action, args, admin); }, code);
        CHECK(state == before);
    }
};

void rules_and_catalog() {
    const auto rules = example();
    CHECK(equipment::catalog(rules) == rules.at("equipment"));
    equipment::validate(Json::object());
    CHECK(equipment::catalog(Json::object()) == Json({{"capacity", 1024}, {"types", Json::object()}}));
    auto hidden = rules;
    hidden["operator"] = 1;
    hidden["equipment"]["private"] = 2;
    hidden["equipment"]["types"]["501"]["private"] = 3;
    CHECK(equipment::catalog(hidden) == rules.at("equipment"));
    reject([] { equipment::validate(nullptr); });
    for (const auto& bad : Json::array({nullptr, 1, Json::array(), {{"unknown", true}},
            {{"capacity", 0}}, {{"capacity", 4097}}, {{"capacity", UINT64_MAX}},
            {{"types", 0}}, {{"types", {{"01", {{"slot", 1}}}}}}})) {
        reject([&] { equipment::validate({{"equipment", bad}}); });
    }
    for (const auto& bad : Json::array({nullptr, Json::object(), {{"slot", 0}}, {{"slot", 1.5}},
            {{"slot", 1}, {"extra", 1}}, {{"slot", 1}, {"salvage", Json::object()}},
            {{"slot", 1}, {"salvage", {{"1", UINT64_MAX}}}}, {{"slot", 1}, {"costs", Json::object()}},
            {{"slot", 1}, {"costs", Json::array({Json::object()})}},
            {{"slot", 1}, {"costs", Json::array({{{"1", false}}})}}})) {
        auto invalid = rules;
        invalid["equipment"]["types"]["501"] = bad;
        reject([&] { equipment::validate(invalid); });
    }
    Player p;
    p.rules["economy"] = {{"slots", 1}};
    reject([&] { equipment::validate(p.rules); }, "INVENTORY_FULL");
    p.rules["economy"] = {{"stackLimit", 1}};
    p.types().erase("501");
    reject([&] { equipment::validate(p.rules); }, "STACK_LIMIT");
    p.rules = rules;
    auto& costs = p.types()["501"]["costs"];
    costs = Json::array();
    while (costs.size() < 254) costs.push_back({{"101", 1}});
    equipment::validate(p.rules);
    costs.push_back({{"101", 1}});
    reject([&] { equipment::validate(p.rules); }, "INVALID_EQUIPMENT_COSTS");
    p.types().clear();
    for (int i = 1; i <= 4097; ++i) p.types()[std::to_string(i)] = {{"slot", 1}};
    reject([&] { equipment::validate(p.rules); }, "TOO_MANY_EQUIPMENT_TYPES");
}

void authorization() {
    Player p;
    const auto before = p.state;
    CHECK(!equipment::apply(p.state, "equipment.unknown", first, p.rules, 0, true));
    p.denied("equipment.grant", standard, "ADMIN_REQUIRED");
    p.denied("equipment.grant", {{"itemId", 501}, {"level", 8}}, "INVALID_FIELDS", true);
    p.denied("equipment.grant", {{"itemId", 999}}, "UNKNOWN_EQUIPMENT_TYPE", true);
    p.denied("equipment.equip", target, "EQUIPMENT_NOT_FOUND");
    reject([&] { equipment::apply(p.state, "equipment.grant", standard, p.rules, -1, true); }, "INVALID_TIME");
    CHECK(p.state == before);
    p.grant();
    CHECK(p.item(1) == Json({{"itemId", 501}, {"slot", 1}, {"level", 1}, {"avatarId", 0}, {"locked", false}}));
    p.denied("equipment.lock", {{"id", 1}, {"locked", 1}}, "INVALID_LOCK");
    p.denied("equipment.equip", {{"id", 1}, {"avatarId", 9}}, "AVATAR_NOT_OWNED");
    p.denied("equipment.equip", {{"id", 1}, {"avatarId", 7}, {"slot", 2}}, "INVALID_FIELDS");
    p.denied("equipment.enhance", {{"id", 1}, {"cost", 0}}, "INVALID_FIELDS");
    p.denied("equipment.salvage", {{"id", 1}, {"items", {{"108", 1}}}}, "INVALID_FIELDS");
    for (const auto& bad : Json::array({nullptr, false, -1, 0, UINT64_MAX, 1.25, "1"})) {
        p.denied("equipment.grant", {{"itemId", bad}}, {}, true);
        p.denied("equipment.unequip", {{"id", bad}});
        p.denied("equipment.equip", {{"id", 1}, {"avatarId", bad}});
    }
    Player other;
    other.grant(503);
    other.denied("equipment.salvage", first, "SALVAGE_DISABLED");
    p.grant();
    other.denied("equipment.lock", {{"id", 2}, {"locked", true}}, "EQUIPMENT_NOT_FOUND");
    CHECK(p.item(2) == p.item(1));
}

void swap_and_retire() {
    Player p;
    const auto roster = p.state.at("world");
    p.grant();
    p.grant(502);
    p.grant(503);
    p.act("equipment.equip", target);
    p.act("equipment.equip", {{"id", 3}, {"avatarId", 7}});
    p.act("equipment.equip", {{"id", 2}, {"avatarId", 7}});
    CHECK(p.item(1).at("avatarId") == 0 && p.item(2).at("avatarId") == 7);
    p.act("equipment.equip", {{"id", 1}, {"avatarId", 8}});
    p.act("equipment.lock", {{"id", 2}, {"locked", true}});
    p.state = Json::parse(p.state.dump());
    p.act("equipment.equip", target);
    p.act("equipment.equip", target);
    CHECK(p.item(1).at("avatarId") == 7 && p.item(2).at("avatarId") == 8);
    CHECK(p.item(3).at("avatarId") == 7 && p.item(2).at("locked") == true);
    CHECK(p.state.at("world") == roster);
    p.types().erase("502");
    p.denied("equipment.equip", {{"id", 1}, {"avatarId", 8}}, "UNKNOWN_EQUIPMENT_TYPE");
    p.act("equipment.unequip", second);
    p.act("equipment.lock", {{"id", 2}, {"locked", false}});
    p.denied("equipment.salvage", second, "UNKNOWN_EQUIPMENT_TYPE");
    p.types()["501"]["slot"] = 2;
    p.denied("equipment.enhance", first, "EQUIPMENT_SLOT_CHANGED");
    p.act("equipment.unequip", first);
    p.denied("equipment.equip", target, "EQUIPMENT_SLOT_CHANGED");
    CHECK(p.item(1).at("slot") == 1);
}

void materials_and_limits() {
    Player p;
    p.grant();
    p.act("equipment.lock", {{"id", 1}, {"locked", true}});
    p.denied("equipment.salvage", first, "EQUIPMENT_LOCKED");
    p.act("equipment.equip", target);
    p.inventory() = {{"101", 6}};
    p.act("equipment.enhance", first);
    CHECK(p.inventory().at("101") == 4 && p.item(1).at("level") == 2);
    p.denied("equipment.enhance", first, "INSUFFICIENT_ITEMS");
    p.inventory()["103"] = 1;
    p.act("equipment.enhance", first);
    CHECK(p.inventory().empty() && p.item(1).at("level") == 3);
    p.denied("equipment.enhance", first, "EQUIPMENT_MAX_LEVEL");
    p.act("equipment.lock", {{"id", 1}, {"locked", false}});
    p.denied("equipment.salvage", first, "EQUIPMENT_IN_USE");
    p.act("equipment.unequip", first);
    p.rules["economy"] = {{"slots", 2}};
    p.inventory() = {{"103", 4}, {"104", 1}};
    p.denied("equipment.salvage", first, "INVENTORY_FULL");
    p.inventory() = {{"102", INT32_MAX}};
    p.denied("equipment.salvage", first, "STACK_LIMIT");
    p.inventory()["102"] = INT32_MAX - 1;
    p.act("equipment.salvage", first);
    CHECK(p.inventory().at("102") == INT32_MAX && p.items().empty());
    p.denied("equipment.salvage", first, "EQUIPMENT_NOT_FOUND");
    p.grant(502);
    CHECK(p.item(2).at("itemId") == 502 && p.equipment_state().at("lastId") == 2);
    p.denied("equipment.enhance", second, "EQUIPMENT_MAX_LEVEL");
    p.rules["equipment"]["capacity"] = 1;
    p.denied("equipment.grant", standard, "EQUIPMENT_FULL", true);
    p.inventory().clear();
    p.act("equipment.salvage", second);
    p.equipment_state()["lastId"] = INT32_MAX - 1;
    p.grant();
    CHECK(p.item(INT32_MAX).at("itemId") == 501);
    p.act("equipment.salvage", {{"id", INT32_MAX}});
    p.denied("equipment.grant", standard, "EQUIPMENT_ID_EXHAUSTED", true);
}

void bulk_loadout() {
    Player p;
    p.grant(501);
    p.grant(502);
    p.grant(503);
    p.grant(503);
    p.act("equipment.equip", target);
    p.act("equipment.equip", {{"id", 2}, {"avatarId", 8}});
    p.act("equipment.equip", {{"id", 4}, {"avatarId", 7}});
    const auto before = p.state;
    const Json request{{"avatarId", 7}, {"ids", {2, 3}}};
    auto plan = equipment::loadout(p.state, request, p.rules);
    CHECK(before == p.state);
    p.denied("equipment.loadout", {{"avatarId", 7}, {"ids", {2, 1}}}, "DUPLICATE_EQUIPMENT_SLOT");
    p.denied("equipment.loadout", {{"avatarId", 7}, {"ids", {2, 99}}}, "EQUIPMENT_NOT_FOUND");
    p.denied("equipment.loadout", {{"avatarId", 99}, {"ids", {2, 3}}}, "AVATAR_NOT_OWNED");
    p.denied("equipment.loadout", {{"avatarId", 7}, {"ids", Json::array()}}, "INVALID_BATCH");
    p.act("equipment.loadout", request);
    CHECK(p.equipment_state() == plan);
    CHECK(p.item(1).at("avatarId") == 8 && p.item(2).at("avatarId") == 7);
    CHECK(p.item(3).at("avatarId") == 7 && p.item(4).at("avatarId") == 0);
}

void invalid_records() {
    Player p;
    p.grant();
    p.grant();
    p.act("equipment.equip", target);
    for (const auto& bad : Json::array({{{"avatarId", 7}}, {{"avatarId", 9}}, {{"slot", -1}},
            {{"level", 256}}, {{"locked", 1}}, {{"itemId", 0}}})) {
        Player corrupt = p;
        corrupt.item(2).update(bad);
        corrupt.denied("equipment.unequip", first);
    }
    Player corrupt = p;
    corrupt.equipment_state()["lastId"] = 1;
    corrupt.denied("equipment.grant", standard, "INVALID_EQUIPMENT", true);
    corrupt = p;
    corrupt.items()["01"] = p.item(2);
    corrupt.denied("equipment.salvage", second, "INVALID_ID");
    corrupt = p;
    corrupt.state["world"]["avatars"]["7"] = nullptr;
    corrupt.denied("equipment.equip", target, "AVATAR_NOT_OWNED");
}

} // namespace

int main() {
    rules_and_catalog();
    authorization();
    swap_and_retire();
    materials_and_limits();
    invalid_records();
    bulk_loadout();
}
