#include <io/xiaohua/domain/supplies.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include "quantities.hpp"

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::supplies {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_definitions = 128, max_history = 1024, max_slots = 4;
constexpr std::int64_t last_second = 253402300799;

std::string key(const Json& id) { return std::to_string(positive(id)); }

const Json& config(const Json& rules) {
    const auto& data = section(rules, "supplies");
    if (data.empty()) throw Error("SUPPLIES_DISABLED");
    return data;
}

void validate_meals(const Json& meals, const Json& rules) {
    const auto& usable = section(section(rules, "economy"), "usable");
    for (const auto& [id, meal] : meals.items()) {
        identifier(id);
        // A second use path could bypass the shared cooldown.
        if (usable.contains(id)) throw Error("DUPLICATE_MEAL_USE");
        fields(meal, {"name", "items", "cooldownSeconds"});
        text(meal.at("name"), 64);
        number(meal.at("cooldownSeconds"), 1, 86400);
        economy::validate_bundle(meal.at("items"), rules);
        for (const auto& [item, count] : meal.at("items").items())
            if (meals.contains(item)) throw Error("INVALID_MEAL_REWARD");
    }
}

void validate_recipes(const Json& recipes, const Json& meals, const Json& rules) {
    for (const auto& [id, recipe] : recipes.items()) {
        identifier(id);
        fields(recipe, {"name", "cost", "itemId", "mastery", "maxBatch"}, {"requiresRecipe"});
        text(recipe.at("name"), 64);
        if (!meals.contains(key(recipe.at("itemId")))) throw Error("UNKNOWN_MEAL");
        number(recipe.at("mastery"), 1, 10000);
        const auto batch = number(recipe.at("maxBatch"), 1, 100);
        economy::validate_bundle(recipe.at("cost"), rules);
        quantities::total(recipe.at("cost"), batch);
        for (const auto& [item, count] : recipe.at("cost").items())
            if (meals.contains(item)) throw Error("INVALID_RECIPE_COST");
    }
    for (const auto& [id, recipe] : recipes.items()) {
        const auto* current = &recipe;
        for (std::size_t depth = 0; current->contains("requiresRecipe"); ++depth) {
            if (depth >= recipes.size()) throw Error("CYCLIC_PREREQUISITES");
            const auto found = recipes.find(key(current->at("requiresRecipe")));
            if (found == recipes.end()) throw Error("INVALID_PREREQUISITES");
            current = &*found;
        }
    }
}

// Stage the bag alone. Paying for a meal can free its output slot. A failed
// grant must leave both the ingredients and the player's progress untouched.
void exchange(Json& state, const Json& cost, const Json& items, const Json& rules) {
    Json pending{{"inventory", state.at("inventory")}};
    economy::consume(pending, cost);
    economy::grant(pending, items, rules);
    state.at("inventory").swap(pending.at("inventory"));
}

void cook(Json& state, const Json& args, const Json& rules) {
    fields(args, {"recipeId", "count"}, {"avatarId"});
    const auto info = inspect(state, args, rules);
    const auto id = key(args.at("recipeId"));
    const auto& recipe = config(rules).at("recipes").at(id);
    const auto count = number(args.at("count"), 1, positive(recipe.at("maxBatch")));
    if (count > 1 && !info.mastered()) throw Error("COOK_MASTERY_REQUIRED");
    const auto& learned = section(section(state, "supplies"), "proficiency");
    if (!learned.contains(id) && learned.size() >= max_history) throw Error("COOK_HISTORY_FULL");
    const auto produced = count * (info.mastered() ? 2 : 1);
    exchange(state, quantities::total(recipe.at("cost"), count), {{std::to_string(info.item_id), produced}}, rules);
    // Retain historical proficiency when an operator lowers a threshold.
    if (!info.mastered()) state["supplies"]["proficiency"][id] = info.proficiency + 1;
}

void slots(Json& state, const Json& args, const Json& data) {
    fields(args, {"itemIds"}, {"slot"});
    const auto& list = args.at("itemIds");
    if (!list.is_array() || list.size() > max_slots) throw Error("INVALID_SUPPLY_SLOTS");
    const auto slot = number(args.value("slot", Json(list.empty() ? 0 : 1)), list.empty() ? 0 : 1, list.size());
    std::set<int> seen;
    const auto& bag = section(state, "inventory");
    for (const auto& value : list) {
        if (!seen.insert(positive(value)).second) throw Error("INVALID_SUPPLY_SLOTS");
        const auto item = key(value);
        if (!data.at("meals").contains(item)) throw Error("UNKNOWN_MEAL");
        if (!bag.contains(item) || !number(bag.at(item))) throw Error("INSUFFICIENT_ITEMS");
    }
    auto& saved = state["supplies"];
    saved["itemIds"] = list;
    saved["slot"] = slot;
}

void use(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {}, {"itemId"});
    const auto id = args.contains("itemId") ? positive(args.at("itemId")) : selected(state);
    if (!id) throw Error("SUPPLY_SLOT_EMPTY");
    const auto item = std::to_string(id);
    const auto& data = config(rules);
    const auto& meals = data.at("meals");
    if (!meals.contains(item)) throw Error("UNKNOWN_MEAL");
    const auto& meal = meals.at(item);
    const auto& saved = section(state, "supplies");
    if (now < number(saved.value("nextUseAt", Json(0)), 0, last_second)) throw Error("SUPPLY_COOLDOWN");
    const auto day = economy::period(now, "daily");
    const auto used = saved.contains("day") && saved.at("day") == day ? number(saved.at("uses")) : 0;
    if (used >= positive(data.at("dailyLimit"))) throw Error("SUPPLY_DAILY_LIMIT");
    const auto next = now + positive(meal.at("cooldownSeconds"));
    if (next > last_second) throw Error("INVALID_TIME");
    exchange(state, {{item, 1}}, meal.at("items"), rules);
    auto& updated = state["supplies"];
    updated["nextUseAt"] = next;
    updated["day"] = day;
    updated["uses"] = used + 1;
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("supplies")) return;
    const auto& data = section(rules, "supplies");
    fields(data, {"dailyLimit", "recipes", "meals"});
    number(data.at("dailyLimit"), 1, 10000);
    const auto& recipes = section(data, "recipes");
    const auto& meals = section(data, "meals");
    if (recipes.empty() || meals.empty() || recipes.size() > max_definitions || meals.size() > max_definitions)
        throw Error("INVALID_SUPPLIES");
    validate_meals(meals, rules);
    validate_recipes(recipes, meals, rules);
}

Json catalog(const Json& rules) {
    return section(rules, "supplies");
}

CookInfo inspect(const Json& state, const Json& args, const Json& rules) {
    const auto& table = config(rules).at("recipes");
    const auto id = key(args.at("recipeId"));
    if (!table.contains(id)) throw Error("UNKNOWN_COOK_RECIPE");
    const auto& recipe = table.at(id);
    const auto& world = section(state, "world");
    const auto& avatars = section(world, "avatars");
    if (avatars.empty()) throw Error("EMPTY_ROSTER");
    const auto avatar = args.contains("avatarId") ? key(args.at("avatarId")) : key(world.value("activeAvatarId", Json(0)));
    if (!avatars.contains(avatar)) throw Error("AVATAR_NOT_OWNED");
    const auto& learned = section(section(state, "supplies"), "proficiency");
    // Re-check the entire chain in case requirements changed since a prior cook.
    const auto* current = &recipe;
    while (current->contains("requiresRecipe")) {
        const auto prior = key(current->at("requiresRecipe"));
        current = &table.at(prior);
        if (number(learned.value(prior, Json(0))) < positive(current->at("mastery")))
            throw Error("COOK_RECIPE_LOCKED");
    }
    return {positive(recipe.at("itemId")), static_cast<int>(number(learned.value(id, Json(0)))),
            positive(recipe.at("mastery"))};
}

int selected(const Json& state) {
    const auto& saved = section(state, "supplies");
    if (!saved.contains("itemIds")) return 0;
    const auto& list = saved.at("itemIds");
    if (!list.is_array() || list.size() > max_slots) throw Error("INVALID_SUPPLY_SLOTS");
    if (list.empty()) return 0;
    return positive(list.at(number(saved.at("slot"), 1, list.size()) - 1));
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "supplies.cook" && action != "supplies.slots" && action != "supplies.use") return false;
    const auto& data = config(rules);
    const auto& saved = section(state, "supplies");
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    if (saved.contains("lastAt") && now < number(saved.at("lastAt"), 0, last_second)) throw Error("CLOCK_ROLLBACK");
    if (action == "supplies.cook") cook(state, args, rules);
    else if (action == "supplies.slots") slots(state, args, data);
    else use(state, args, rules, now);
    state["supplies"]["lastAt"] = now;
    return true;
}
} // namespace io::xiaohua::domain::supplies
