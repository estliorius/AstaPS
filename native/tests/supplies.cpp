#include <io/xiaohua/domain/supplies.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
using std::string_view;
constexpr std::int64_t reset = 86400 - 4 * 3600;
const Json empty = Json::object(), basic{{"recipeId", 1}, {"count", 1}}, batch{{"recipeId", 1}, {"count", 3}};
const Json advanced{{"recipeId", 2}, {"count", 1}, {"avatarId", 8}}, bag{{"itemId", 106}};

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Supplies assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (error.what() == code) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
}

Json example() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / "supplies.json");
    require(file.good());
    auto rules = Json::parse(file);
    supplies::validate(rules);
    return rules;
}

struct Player {
    Json rules = example();
    Json state{{"world", {{"activeAvatarId", 7}, {"avatars", {{"7", empty}, {"8", empty}}}}},
               {"inventory", {{"101", 10}, {"102", 2}}}};
    std::int64_t now = 100;
    const Json& saved() const { return state.at("supplies"); }
    const Json& inventory() const { return state.at("inventory"); }
    void run(string_view action, const Json& args) {
        require(supplies::apply(state, action, args, rules, now, false));
    }
    void denied(string_view code, string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
};

void validation() {
    const auto config = example();
    require(supplies::catalog(config) == config.at("supplies"));
    supplies::validate(empty);
    require(supplies::catalog(empty).empty());
    auto invalid = [&](const char* path, const Json& value, string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = config;
        copy[Json::json_pointer(path)] = value;
        reject(code, [&] { supplies::validate(copy); }, at);
    };
    invalid("/supplies", Json::array(), "INVALID_SECTION");
    invalid("/supplies/dailyLimit", 0, "OUT_OF_RANGE");
    invalid("/supplies/meals/106/cooldownSeconds", 86401, "OUT_OF_RANGE");
    invalid("/supplies/meals/106/level", 9, "INVALID_FIELDS");
    invalid("/supplies/meals/106/items/107", 1, "INVALID_MEAL_REWARD");
    invalid("/supplies/recipes/1/extra", true, "INVALID_FIELDS");
    invalid("/supplies/recipes/1/itemId", 99, "UNKNOWN_MEAL");
    invalid("/supplies/recipes/1/cost/106", 1, "INVALID_RECIPE_COST");
    invalid("/supplies/recipes/1/cost/101", INT32_MAX, "STACK_LIMIT");
    invalid("/supplies/recipes/1/requiresRecipe", 2, "CYCLIC_PREREQUISITES");
    invalid("/supplies/recipes/2/requiresRecipe", 8, "INVALID_PREREQUISITES");
    invalid("/supplies/recipes/2/maxBatch", 101, "OUT_OF_RANGE");
    invalid("/supplies/recipes/2/mastery", 0, "OUT_OF_RANGE");
    invalid("/economy/usable", {{"107", {{"items", {{"101", 1}}}}}}, "DUPLICATE_MEAL_USE");
}

void cooking() {
    Player p;
    require(!supplies::apply(p.state, "supplies.grant", empty, p.rules, p.now, true));
    p.denied("COOK_MASTERY_REQUIRED", "supplies.cook", batch);
    p.denied("COOK_RECIPE_LOCKED", "supplies.cook", advanced);
    p.denied("INVALID_FIELDS", "supplies.cook", {{"recipeId", 1}, {"count", 1}, {"quality", 2}});
    p.denied("AVATAR_NOT_OWNED", "supplies.cook", {{"recipeId", 1}, {"count", 1}, {"avatarId", 9}});
    p.denied("UNKNOWN_COOK_RECIPE", "supplies.cook", {{"recipeId", 9}, {"count", 1}});
    p.denied("INVALID_NUMBER", "supplies.cook", {{"recipeId", 1}, {"count", UINT64_MAX}});
    p.rules["economy"]["slots"] = 2;
    p.denied("INVENTORY_FULL", "supplies.cook", basic);
    p.rules["economy"]["slots"] = 4;
    p.run("supplies.cook", basic);
    require(p.saved().at("proficiency").at("1") == 1 && p.inventory().at("106") == 1);
    p.denied("COOK_MASTERY_REQUIRED", "supplies.cook", batch);
    p.run("supplies.cook", basic);
    require(p.inventory().at("106") == 2 && supplies::inspect(p.state, basic, p.rules).mastered());
    p.state = Json::parse(p.state.dump());
    p.denied("OUT_OF_RANGE", "supplies.cook", {{"recipeId", 1}, {"count", 6}});
    p.rules["economy"]["stackLimit"] = 7;
    p.denied("STACK_LIMIT", "supplies.cook", batch);
    p.rules["economy"]["stackLimit"] = 10;
    p.run("supplies.cook", batch);
    p.run("supplies.cook", advanced);
    require(p.saved().at("proficiency") == Json{{"1", 2}, {"2", 1}});
    require(p.inventory() == Json{{"101", 4}, {"102", 1}, {"106", 8}, {"107", 1}});
    p.rules["supplies"]["recipes"]["1"]["mastery"] = 3;
    p.denied("COOK_RECIPE_LOCKED", "supplies.cook", advanced);
    p.state["world"].erase("avatars");
    p.denied("EMPTY_ROSTER", "supplies.cook", basic);
    p.rules = empty;
    p.denied("SUPPLIES_DISABLED", "supplies.cook", basic);
}

void quick_use() {
    Player p;
    const Json slots{{"itemIds", {106, 107}}, {"slot", 2}};
    p.denied("SUPPLY_SLOT_EMPTY", "supplies.use", empty);
    p.denied("INSUFFICIENT_ITEMS", "supplies.slots", slots);
    p.denied("UNKNOWN_MEAL", "supplies.use", {{"itemId", 101}});
    p.state["inventory"] = {{"106", 3}, {"107", 2}};
    p.rules["supplies"]["dailyLimit"] = 2;
    p.now = reset - 10;
    p.denied("INVALID_SUPPLY_SLOTS", "supplies.slots", {{"itemIds", {106, 106}}});
    p.denied("OUT_OF_RANGE", "supplies.slots", {{"itemIds", {106}}, {"slot", 2}});
    p.run("supplies.slots", slots);
    require(supplies::selected(p.state) == 107);
    p.rules["economy"]["slots"] = 2;
    p.denied("INVENTORY_FULL", "supplies.use", empty);
    p.rules["economy"]["slots"] = 4;
    p.run("supplies.use", empty);
    require(p.saved().at("nextUseAt") == reset - 4 && p.saved().at("uses") == 1);
    require(p.inventory().at("108") == 1 && p.inventory().at("107") == 1);
    p.state = Json::parse(p.state.dump());
    p.run("supplies.slots", {{"itemIds", {106}}});
    p.denied("SUPPLY_COOLDOWN", "supplies.use", bag);
    p.denied("INVALID_FIELDS", "supplies.use", {{"ignoreCooldown", true}});
    p.now = reset - 4;
    p.run("supplies.use", bag);
    require(p.inventory().at("103") == 1 && p.saved().at("uses") == 2);
    p.now = reset - 1;
    p.denied("SUPPLY_DAILY_LIMIT", "supplies.use", empty);
    p.now = reset;
    p.run("supplies.use", empty);
    require(p.saved().at("uses") == 1 && p.inventory().at("103") == 2);
    --p.now;
    p.denied("CLOCK_ROLLBACK", "supplies.use", empty);
    p.now = reset + 3;
    p.run("supplies.use", empty);
    require(!p.inventory().contains("106"));
    p.now += 86400;
    p.denied("INSUFFICIENT_ITEMS", "supplies.use", empty);
    p.run("supplies.slots", {{"itemIds", Json::array()}});
    require(supplies::selected(p.state) == 0);
}
} // namespace

int main() {
    validation();
    cooking();
    quick_use();
}
