#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace io::xiaohua::domain::gear {
namespace {
using rule_data::fields;
using rule_data::section;
using Ids = std::set<std::int32_t>;
constexpr std::size_t max_avatars = 128;
constexpr std::size_t max_selections = 16;

Ids unique(const Json& list, std::size_t limit, bool empty = false) {
    if (!list.is_array() || (!empty && list.empty()) || list.size() > limit) throw Error("INVALID_BATCH");
    Ids ids;
    for (const auto& id : list) {
        if (!ids.insert(positive(id)).second) throw Error("DUPLICATE_ID");
    }
    return ids;
}

const Json& base(const Json& rules, std::string_view type) {
    const auto& types = section(section(rules, "equipment"), "types");
    if (!types.contains(type)) throw Error("UNKNOWN_EQUIPMENT_TYPE");
    return types.at(type);
}

const Json& instance(const Json& state, std::string_view key) {
    const auto& items = section(section(state, "equipment"), "items");
    if (!items.contains(key)) throw Error("EQUIPMENT_NOT_FOUND");
    return items.at(key);
}

const Json& definition(const Json& rules, const Json& item, std::string_view kind) {
    const auto type = std::to_string(positive(item.at("itemId")));
    const auto& table = section(section(rules, "gear"), "types");
    if (!table.contains(type) || table.at(type).at("kind") != std::string(kind)) throw Error("INVALID_GEAR_KIND");
    if (base(rules, type).at("slot") != item.at("slot")) throw Error("EQUIPMENT_SLOT_CHANGED");
    return table.at(type);
}

const Json& next_cost(const Json& item, const Json& rules) {
    const auto& type = base(rules, std::to_string(positive(item.at("itemId"))));
    const auto level = static_cast<std::size_t>(number(item.at("level"), 1, 255));
    if (!type.contains("costs") || type.at("costs").size() < level) throw Error("EQUIPMENT_MAX_LEVEL");
    return type.at("costs").at(level - 1);
}

void validate_steps(const Json& spec, const Json& type, const Json& rules, bool refining) {
    const auto key = refining ? "refinements" : "promotions";
    if (!spec.contains(key)) return;
    const auto& steps = spec.at(key);
    if (!steps.is_array() || steps.empty() || steps.size() > max_rank) throw Error("INVALID_GEAR_STEPS");
    const auto highest = 1 + (type.contains("costs") ? type.at("costs").size() : 0);
    std::int64_t previous = 0;
    for (const auto& step : steps) {
        fields(step, {refining ? "copies" : "level", "cost"});
        economy::validate_bundle(step.at("cost"), rules);
        if (refining) number(step.at("copies"), 1, 8);
        else previous = number(step.at("level"), previous + 1, static_cast<std::int64_t>(highest));
    }
}

const Json& metadata(const Json& state, const std::string& key) {
    const auto& entry = section(section(section(state, "gear"), "items"), key);
    ranks(entry);
    return entry;
}

void improve(Json& state, const Json& args, const Json& rules, bool refine) {
    if (refine) fields(args, {"id", "copies"});
    else fields(args, {"id", "kind"}, {"materialId"});
    const auto key = std::to_string(positive(args.at("id")));
    const auto& item = instance(state, key);
    const auto kind = refine ? std::string("weapon") : text(args.at("kind"), 16);
    const auto& spec = definition(rules, item, kind);
    const auto rank = refine ? "refinement" : "promotion";
    const auto table = refine ? "refinements" : "promotions";
    const auto current = metadata(state, key).value(rank, 0U);
    if (!spec.contains(table) || current >= spec.at(table).size()) throw Error("GEAR_MAX_RANK");
    const auto& step = spec.at(table).at(current);
    const auto& cost = step.at("cost");
    Ids copies;
    if (refine) {
        copies = unique(args.at("copies"), 8);
        if (copies.size() != static_cast<std::size_t>(positive(step.at("copies")))) throw Error("INVALID_REFINEMENT");
        for (const auto id : copies) {
            const auto copy_key = std::to_string(id);
            const auto& copy = instance(state, copy_key);
            if (copy_key == key || copy.at("itemId") != item.at("itemId") || copy.at("slot") != item.at("slot"))
                throw Error("INVALID_REFINEMENT");
            if (copy.at("locked") == true) throw Error("EQUIPMENT_LOCKED");
            if (copy.at("avatarId") != 0) throw Error("EQUIPMENT_IN_USE");
            const auto& extra = metadata(state, copy_key);
            if (extra.value("favorite", false)) throw Error("EQUIPMENT_FAVORITE");
            if (copy.at("level") != 1 || extra.contains("refinement") || extra.contains("promotion"))
                throw Error("GEAR_ALREADY_IMPROVED");
        }
    } else {
        if (positive(item.at("level")) < positive(step.at("level"))) throw Error("GEAR_LEVEL_REQUIRED");
        if (args.contains("materialId") &&
            (cost.size() != 1 || !cost.contains(std::to_string(positive(args.at("materialId"))))))
            throw Error("EQUIPMENT_COST_MISMATCH");
    }
    economy::consume(state, cost);
    auto& items = state["gear"]["items"];
    items[key][rank] = current + 1;
    for (const auto id : copies) {
        const auto copy_key = std::to_string(id);
        state.at("equipment").at("items").erase(copy_key);
        items.erase(copy_key);
    }
}

void salvage(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"ids"}, {"itemId"});
    const auto ids = unique(args.at("ids"), 32);
    if (args.contains("itemId")) positive(args.at("itemId"));
    // Reuse the single-item salvage path on one private candidate. A later
    // locked item or a full reward stack must undo all earlier removals.
    Json candidate{{"equipment", state.at("equipment")}, {"inventory", state.at("inventory")},
                   {"world", {{"avatars", section(section(state, "world"), "avatars")}}},
                   {"gear", section(state, "gear")}};
    for (auto id : ids) {
        const auto& item = instance(candidate, std::to_string(id));
        definition(rules, item, "artifact");
        if (args.contains("itemId") && item.at("itemId") != args.at("itemId")) throw Error("INVALID_GEAR_KIND");
        equipment::apply(candidate, "equipment.salvage", {{"id", id}}, rules, now, false);
    }
    for (auto part : {"equipment", "inventory", "gear"}) state[part] = std::move(candidate.at(part));
}

void subset(const Ids& allowed, const Ids& selected) {
    for (auto id : selected) {
        if (!allowed.contains(id)) throw Error("INVALID_GEAR_FILTER");
    }
}

void preferences(Json& state, const Json& args, const Json& rules, std::string_view action) {
    const bool preset = action != "gear.filter";
    if (action == "gear.preset.delete") fields(args, {"avatarId", "index"});
    else if (preset) fields(args, {"avatarId", "index", "sets", "slots", "priority", "secondary", "all"});
    else fields(args, {"avatarId", "sets", "slots"});
    const auto avatar = std::to_string(positive(args.at("avatarId")));
    if (!section(section(state, "world"), "avatars").contains(avatar)) throw Error("AVATAR_NOT_OWNED");
    const auto section_key = preset ? "presets" : "filters";
    const auto& history = section(section(state, "gear"), section_key);
    const auto index = preset ? std::to_string(number(args.at("index"), 1, 8)) : "";
    if (preset && section(history, avatar).size() > 8) throw Error("INVALID_GEAR_STATE");
    if (action == "gear.preset.delete") {
        if (!section(history, avatar).contains(index)) throw Error("UNKNOWN_GEAR_PRESET");
        state["gear"]["presets"][avatar].erase(index);
        if (state.at("gear").at("presets").at(avatar).empty()) state["gear"]["presets"].erase(avatar);
        return;
    }
    if (!history.contains(avatar) && history.size() >= max_avatars) throw Error("GEAR_PREFERENCES_FULL");
    const auto selected = unique(args.at("sets"), max_selections, true);
    std::map<std::int32_t, Ids> slots;
    Ids sets, properties;
    for (const auto& [id, spec] : rules.at("gear").at("types").items()) {
        if (spec.at("kind") != "artifact") continue;
        const auto set = positive(spec.at("setId"));
        sets.insert(set);
        if (!selected.empty() && !selected.contains(set)) continue;
        auto& available = slots[positive(base(rules, id).at("slot"))];
        for (const auto& prop : spec.at("properties")) {
            available.insert(positive(prop));
            properties.insert(positive(prop));
        }
    }
    subset(sets, selected);
    const auto& filters = args.at("slots");
    if (!filters.is_array() || filters.size() > max_selections) throw Error("INVALID_GEAR_FILTER");
    Ids seen;
    for (const auto& filter : filters) {
        if (preset) fields(filter, {"slot", "main"});
        else fields(filter, {"slot", "main", "affixes"});
        const auto slot = positive(filter.at("slot"));
        if (!seen.insert(slot).second || !slots.contains(slot)) throw Error("INVALID_GEAR_FILTER");
        const auto main = positive(filter.at("main"));
        if (!slots.at(slot).contains(main)) throw Error("INVALID_GEAR_FILTER");
        if (!preset) {
            const auto affixes = unique(filter.at("affixes"), max_selections, true);
            if (affixes.contains(main)) throw Error("INVALID_GEAR_FILTER");
            subset(slots.at(slot), affixes);
        }
    }
    if (preset) {
        if (!args.at("all").is_boolean()) throw Error("INVALID_GEAR_FILTER");
        const auto first = unique(args.at("priority"), max_selections, true);
        const auto second = unique(args.at("secondary"), max_selections, true);
        subset(properties, first);
        subset(properties, second);
        for (auto prop : first) if (second.contains(prop)) throw Error("INVALID_GEAR_FILTER");
        state["gear"]["presets"][avatar][index] = args;
    } else {
        state["gear"]["filters"][avatar] = args;
    }
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("gear")) return;
    const auto& config = section(rules, "gear");
    fields(config, {"types"});
    const auto& types = section(config, "types");
    if (types.empty() || types.size() > 4096) throw Error("INVALID_GEAR_TYPES");
    for (const auto& [key, spec] : types.items()) {
        identifier(key);
        const auto& type = base(rules, key);
        if (!spec.contains("kind")) throw Error("INVALID_GEAR_KIND");
        if (spec.at("kind") == "weapon") {
            fields(spec, {"kind"}, {"promotions", "refinements"});
            validate_steps(spec, type, rules, true);
        } else if (spec.at("kind") == "artifact") {
            fields(spec, {"kind", "setId", "properties"}, {"promotions"});
            positive(spec.at("setId"));
            unique(spec.at("properties"), max_selections);
        } else throw Error("INVALID_GEAR_KIND");
        validate_steps(spec, type, rules, false);
    }
}

Json catalog(const Json& rules) {
    return section(rules, "gear");
}

Json surplus(const Json& state, const Json& catalog, std::int32_t id, const Json& offered) {
    const auto& item = instance(state, std::to_string(id));
    definition(catalog, item, "weapon");
    const auto& cost = next_cost(item, catalog);
    economy::validate_bundle(offered, catalog);
    auto extra = offered;
    const auto& bag = section(state, "inventory");
    for (const auto& [key, units] : offered.items()) {
        if (!bag.contains(key) || positive(bag.at(key)) < positive(units)) throw Error("INSUFFICIENT_ITEMS");
    }
    for (const auto& [key, units] : cost.items()) {
        const auto difference = extra.value(key, 0) - positive(units);
        if (difference < 0) throw Error("EQUIPMENT_COST_MISMATCH");
        if (difference) extra[key] = difference;
        else extra.erase(key);
    }
    return extra;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/) {
    if (action != "gear.promote" && action != "gear.refine" && action != "gear.upgrade" &&
        action != "gear.salvage" && action != "gear.favorite" && action != "gear.filter" &&
        action != "gear.preset.save" && action != "gear.preset.delete") return false;
    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    if (section(rules, "gear").empty()) throw Error("GEAR_DISABLED");
    const auto& gear = section(state, "gear");
    if (section(gear, "items").size() > 4096) throw Error("INVALID_GEAR_STATE");
    if (action == "gear.filter" || action.starts_with("gear.preset.")) {
        preferences(state, args, rules, action);
        return true;
    }
    equipment::check_state(state);
    if (!state.contains("inventory")) throw Error("INVALID_INVENTORY");
    if (action == "gear.promote" || action == "gear.refine") {
        improve(state, args, rules, action == "gear.refine");
    } else if (action == "gear.salvage") {
        salvage(state, args, rules, now);
    } else {
        if (action == "gear.favorite") fields(args, {"id", "favorite"});
        else fields(args, {"id", "items"});
        const auto key = std::to_string(positive(args.at("id")));
        const auto& item = instance(state, key);
        definition(rules, item, "artifact");
        metadata(state, key);
        if (action == "gear.favorite") {
            if (!args.at("favorite").is_boolean()) throw Error("INVALID_FAVORITE");
            state["gear"]["items"][key]["favorite"] = args.at("favorite");
        } else {
            economy::validate_bundle(args.at("items"), rules);
            if (args.at("items") != next_cost(item, rules)) throw Error("EQUIPMENT_COST_MISMATCH");
            equipment::apply(state, "equipment.enhance", {{"id", args.at("id")}}, rules, now, false);
        }
    }
    return true;
}
} // namespace io::xiaohua::domain::gear
