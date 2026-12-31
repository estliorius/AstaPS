#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/equipment.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Gear assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(std::string_view code, F&& action, std::source_location at = std::source_location::current()) {
    try {
        action();
    } catch (const Error& error) {
        if (error.what() == code) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
}

Json sample() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/gear.json");
    require(file.good());
    auto rules = Json::parse(file);
    equipment::validate(rules);
    gear::validate(rules);
    return rules;
}

const Json empty = Json::object();
struct Player {
    Json rules = sample();
    Json state = Json::parse(R"({"inventory":{"101":20},"world":{"avatars":{"7":{}}}})");
    Player() {
        for (int type : {501, 501, 501, 501, 601, 602}) {
            require(equipment::apply(state, "equipment.grant", {{"itemId", type}}, rules, 100, true));
        }
    }
    void run(std::string_view action, const Json& args) {
        require(equipment::apply(state, action, args, rules, 100, false) ||
                gear::apply(state, action, args, rules, 100, false));
    }
    void denied(std::string_view code, std::string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
};

void validation() {
    gear::validate(empty);
    require(gear::catalog(empty) == empty);
    Player p;
    require(!gear::apply(p.state, "other", empty, p.rules, 100, false));
    auto invalid = [&](const char* path, const Json& value, std::string_view code) {
        auto rules = p.rules;
        rules[Json::json_pointer(std::string("/gear/types/") + path)] = value;
        reject(code, [&] { gear::validate(rules); });
    };
    invalid("999", empty, "UNKNOWN_EQUIPMENT_TYPE");
    invalid("501/promotions/0/level", 4, "OUT_OF_RANGE");
    invalid("501/promotions/1/level", 2, "OUT_OF_RANGE");
    invalid("501/refinements/0/copies", 9, "OUT_OF_RANGE");
    invalid("501/refinements/0/cost/101", UINT64_MAX, "INVALID_NUMBER");
    invalid("601/properties", {81, 81}, "DUPLICATE_ID");
    invalid("601/kind", "other", "INVALID_GEAR_KIND");
    p.rules.erase("gear");
    p.denied("GEAR_DISABLED", "gear.promote", empty);
    p.run("equipment.enhance", {{"id", 1}});
}

void weapons() {
    Player p;
    auto before = p.state;
    require(gear::surplus(p.state, p.rules, 1, {{"101", 5}}) == Json{{"101", 3}});
    reject("INSUFFICIENT_ITEMS", [&] { gear::surplus(p.state, p.rules, 1, {{"101", 21}}); });
    reject("EQUIPMENT_COST_MISMATCH", [&] { gear::surplus(p.state, p.rules, 1, {{"101", 1}}); });
    require(p.state == before);
    const Json promote{{"id", 1}, {"kind", "weapon"}};
    p.denied("GEAR_LEVEL_REQUIRED", "gear.promote", promote);
    p.run("equipment.enhance", {{"id", 1}});
    p.run("gear.promote", promote);
    p.denied("GEAR_LEVEL_REQUIRED", "gear.promote", promote);
    const Json refine{{"id", 1}, {"copies", {2}}};
    p.denied("INVALID_REFINEMENT", "gear.refine", {{"id", 1}, {"copies", {1}}});
    p.denied("INVALID_REFINEMENT", "gear.refine", {{"id", 1}, {"copies", {5}}});
    p.denied("EQUIPMENT_NOT_FOUND", "gear.refine", {{"id", 1}, {"copies", {7}}});
    p.run("equipment.lock", {{"id", 2}, {"locked", true}});
    p.denied("EQUIPMENT_LOCKED", "gear.refine", refine);
    p.run("equipment.lock", {{"id", 2}, {"locked", false}});
    p.run("equipment.equip", {{"id", 2}, {"avatarId", 7}});
    p.denied("EQUIPMENT_IN_USE", "gear.refine", refine);
    p.run("equipment.unequip", {{"id", 2}});
    p.run("gear.refine", refine);
    require(!p.state.at("equipment").at("items").contains("2"));
    p.denied("DUPLICATE_ID", "gear.refine", {{"id", 1}, {"copies", {3, 3}}});
    p.state["inventory"] = empty;
    const Json last{{"id", 1}, {"copies", {3, 4}}};
    p.denied("INSUFFICIENT_ITEMS", "gear.refine", last);
    p.state["inventory"]["101"] = 2;
    p.run("gear.refine", last);
    p.denied("GEAR_MAX_RANK", "gear.refine", last);
    require(p.state.at("gear").at("items").at("1") == Json{{"promotion", 1}, {"refinement", 2}});
    p.run("equipment.salvage", {{"id", 1}});
    require(!p.state.at("gear").at("items").contains("1"));
}

void artifacts() {
    Player p;
    const Json batch{{"ids", {5, 6}}};
    p.denied("EQUIPMENT_COST_MISMATCH", "gear.upgrade", {{"id", 5}, {"items", {{"101", 1}}}});
    p.run("gear.upgrade", {{"id", 5}, {"items", {{"101", 2}}}});
    p.denied("EQUIPMENT_COST_MISMATCH", "gear.promote", {{"id", 5}, {"kind", "artifact"}, {"materialId", 102}});
    p.run("gear.promote", {{"id", 5}, {"kind", "artifact"}, {"materialId", 101}});
    p.run("gear.favorite", {{"id", 6}, {"favorite", true}});
    p.denied("EQUIPMENT_FAVORITE", "equipment.salvage", {{"id", 6}});
    p.denied("EQUIPMENT_FAVORITE", "gear.salvage", batch);
    p.run("gear.favorite", {{"id", 6}, {"favorite", false}});
    p.denied("INVALID_GEAR_KIND", "gear.salvage", {{"ids", {5, 1}}});
    p.denied("DUPLICATE_ID", "gear.salvage", {{"ids", {5, 5}}});
    p.run("equipment.lock", {{"id", 6}, {"locked", true}});
    p.denied("EQUIPMENT_LOCKED", "gear.salvage", batch);
    p.run("equipment.lock", {{"id", 6}, {"locked", false}});
    p.state["inventory"]["102"] = INT32_MAX - 2;
    p.denied("STACK_LIMIT", "gear.salvage", batch);
    p.state["inventory"].erase("102");
    p.run("gear.salvage", batch);
    require(p.state.at("inventory").at("102") == 3 && p.state.at("gear").at("items").empty());
}

void filters() {
    Player p;
    Json filter = Json::parse(R"({"avatarId":7,"sets":[41],"slots":[{"slot":3,"main":81,"affixes":[82]}]})");
    p.run("gear.filter", filter);
    filter["slots"][0]["affixes"] = Json::array({84});
    p.denied("INVALID_GEAR_FILTER", "gear.filter", filter);
    filter["avatarId"] = 9;
    p.denied("AVATAR_NOT_OWNED", "gear.filter", filter);
    auto preset = Json::parse(R"({"avatarId":7,"index":1,"sets":[41],"slots":[],"priority":[81],"secondary":[82],"all":false})");
    p.run("gear.preset.save", preset);
    preset["secondary"] = Json::array({81});
    p.denied("INVALID_GEAR_FILTER", "gear.preset.save", preset);
    p.run("gear.preset.delete", {{"avatarId", 7}, {"index", 1}});
    p.denied("UNKNOWN_GEAR_PRESET", "gear.preset.delete", {{"avatarId", 7}, {"index", 1}});
}
} // namespace

int main() {
    validation();
    weapons();
    artifacts();
    filters();
}
