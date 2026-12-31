#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace io::xiaohua::domain::equipment {
namespace {

constexpr std::size_t max_items = 4096;
constexpr std::size_t max_types = 4096;
constexpr std::size_t max_level = 255;

using rule_data::fields;
using rule_data::section;

std::size_t capacity(const Json& config) {
    return config.contains("capacity") ? number(config.at("capacity"), 1, max_items) : 1024;
}

void check_materials(const Json& materials, const Json& rules) {
    economy::validate_bundle(materials, rules);
}

const Json& definition(const Json& config, std::int32_t id) {
    const auto& types = section(config, "types");
    const auto it = types.find(std::to_string(id));
    if (it == types.end()) throw Error("UNKNOWN_EQUIPMENT_TYPE");
    return *it;
}

const Json& current_type(const Json& config, const Json& item) {
    const auto& type = definition(config, positive(item.at("itemId")));
    if (type.at("slot") != item.at("slot")) throw Error("EQUIPMENT_SLOT_CHANGED");
    return type;
}

void check_owner(const Json& avatars, std::int32_t avatar) {
    const auto it = avatars.find(std::to_string(avatar));
    if (it == avatars.end() || !it->is_object()) throw Error("AVATAR_NOT_OWNED");
}

// Build a transient index from the single persisted owner field. Never resolve
// duplicate occupancy by choosing whichever item the JSON iterator sees first.
using Slots = std::map<std::pair<std::int32_t, std::int32_t>, Json*>;

Slots check_records(Json& equipment, const Json& avatars) {
    fields(equipment, {"lastId", "items"});
    const auto last = number(equipment.at("lastId"));
    auto& items = equipment.at("items");
    if (!items.is_object() || items.size() > max_items) throw Error("INVALID_EQUIPMENT");
    Slots slots;
    for (auto& [key, item] : items.items()) {
        if (identifier(key) > last) throw Error("INVALID_EQUIPMENT");
        fields(item, {"itemId", "slot", "level", "locked", "avatarId"});
        positive(item.at("itemId"));
        number(item.at("level"), 1, max_level);
        if (!item.at("locked").is_boolean()) throw Error("INVALID_EQUIPMENT");
        const auto slot = positive(item.at("slot"));
        const auto avatar = static_cast<std::int32_t>(number(item.at("avatarId")));
        if (!avatar) continue;
        check_owner(avatars, avatar);
        if (!slots.emplace(std::pair{avatar, slot}, &item).second) throw Error("DUPLICATE_EQUIPMENT_SLOT");
    }
    return slots;
}

void grant(Json& equipment, const Json& config, std::int32_t id) {
    const auto slot = positive(definition(config, id).at("slot"));
    auto& items = equipment.at("items");
    if (items.size() >= capacity(config)) throw Error("EQUIPMENT_FULL");
    const auto last = number(equipment.at("lastId"));
    if (last == INT32_MAX) throw Error("EQUIPMENT_ID_EXHAUSTED");
    items[std::to_string(last + 1)] = {
        {"itemId", id}, {"slot", slot}, {"level", 1}, {"locked", false}, {"avatarId", 0}};
    equipment.at("lastId") = last + 1;
}

void equip(Json& item, const Slots& slots, const Json& avatars, const Json& config, std::int32_t target) {
    check_owner(avatars, target);
    auto& previous = item.at("avatarId");
    if (previous == target) return;
    auto occupant = slots.find({target, positive(item.at("slot"))});
    if (occupant != slots.end()) {
        auto& displaced = *occupant->second;
        // A swap also equips the displaced item. Moving it to storage does
        // not require its type to be active in today's rules.
        if (previous != 0) current_type(config, displaced);
        displaced.at("avatarId") = previous;
    }
    previous = target;
}

void enhance(Json& state, Json& item, const Json& type) {
    const auto level = static_cast<std::size_t>(positive(item.at("level")));
    if (level >= max_level || !type.contains("costs") || level > type.at("costs").size()) {
        throw Error("EQUIPMENT_MAX_LEVEL");
    }
    const auto& cost = type.at("costs").at(level - 1);
    economy::consume(state, cost);
    item.at("level") = level + 1;
}

} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& config = section(rules, "equipment");
    fields(config, {}, {"capacity", "types"});
    capacity(config);
    const auto& types = section(config, "types");
    if (types.size() > max_types) throw Error("TOO_MANY_EQUIPMENT_TYPES");
    for (const auto& [id, type] : types.items()) {
        identifier(id);
        fields(type, {"slot"}, {"costs", "salvage"});
        positive(type.at("slot"));
        if (type.contains("costs")) {
            const auto& costs = type.at("costs");
            if (!costs.is_array() || costs.size() >= max_level) throw Error("INVALID_EQUIPMENT_COSTS");
            for (const auto& cost : costs) check_materials(cost, rules);
        }
        if (type.contains("salvage")) check_materials(type.at("salvage"), rules);
    }
}

void check_state(Json& state) {
    if (!state.contains("equipment")) throw Error("EQUIPMENT_NOT_FOUND");
    check_records(state.at("equipment"), section(section(state, "world"), "avatars"));
}

Json catalog(const Json& rules) {
    const auto& config = section(rules, "equipment");
    Json types = Json::object();
    for (const auto& [id, type] : section(config, "types").items()) {
        for (auto field : {"slot", "costs", "salvage"}) {
            if (type.contains(field)) types[id][field] = type.at(field);
        }
    }
    return {{"capacity", capacity(config)}, {"types", std::move(types)}};
}

Json loadout(const Json& state, const Json& args, const Json& rules) {
    fields(args, {"avatarId", "ids"});
    const auto target = positive(args.at("avatarId"));
    const auto& ids = args.at("ids");
    if (!ids.is_array() || ids.empty() || ids.size() > 32) throw Error("INVALID_BATCH");
    const auto& config = section(rules, "equipment");
    const auto& avatars = section(section(state, "world"), "avatars");
    check_owner(avatars, target);
    if (!state.contains("equipment")) throw Error("EQUIPMENT_NOT_FOUND");
    auto proposed = state.at("equipment");
    const auto slots = check_records(proposed, avatars);
    auto& items = proposed.at("items");
    std::set<std::int32_t> seen;
    // Each swap touches a distinct slot, so the index built before the first
    // swap stays valid for every subsequent move, including other owners.
    for (const auto& value : ids) {
        const auto item = items.find(std::to_string(positive(value)));
        if (item == items.end()) throw Error("EQUIPMENT_NOT_FOUND");
        current_type(config, *item);
        if (!seen.insert(positive(item->at("slot"))).second) throw Error("DUPLICATE_EQUIPMENT_SLOT");
        equip(*item, slots, avatars, config, target);
    }
    return proposed;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin) {
    if (action == "equipment.loadout") {
        auto proposed = loadout(state, args, rules);
        state.at("equipment").swap(proposed);
        return true;
    }
    if (action == "equipment.grant") {
        if (!admin) throw Error("ADMIN_REQUIRED");
        fields(args, {"itemId"});
    } else if (action == "equipment.equip") {
        fields(args, {"id", "avatarId"});
    } else if (action == "equipment.lock") {
        fields(args, {"id", "locked"});
        if (!args.at("locked").is_boolean()) throw Error("INVALID_LOCK");
    } else if (action == "equipment.unequip" || action == "equipment.enhance" || action == "equipment.salvage") {
        fields(args, {"id"});
    } else {
        return false;
    }

    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    if (!state.is_object()) throw Error("INVALID_EQUIPMENT");
    const auto& config = section(rules, "equipment");
    const auto& avatars = section(section(state, "world"), "avatars");
    // Avoid creating an empty section in an old save on a rejected command.
    Json initial;
    if (!state.contains("equipment")) initial = {{"lastId", 0}, {"items", Json::object()}};
    auto& equipment = initial.is_null() ? state.at("equipment") : initial;
    const auto slots = check_records(equipment, avatars);
    if (action == "equipment.grant") {
        grant(equipment, config, positive(args.at("itemId")));
        if (!initial.is_null()) state["equipment"] = std::move(initial);
        return true;
    }

    auto& items = equipment.at("items");
    const auto it = items.find(std::to_string(positive(args.at("id"))));
    if (it == items.end()) throw Error("EQUIPMENT_NOT_FOUND");
    auto& item = *it;
    if (action == "equipment.lock") {
        item.at("locked") = args.at("locked");
    } else if (action == "equipment.unequip") {
        item.at("avatarId") = 0;
    } else {
        const auto& type = current_type(config, item);
        if (action == "equipment.equip") {
            equip(item, slots, avatars, config, positive(args.at("avatarId")));
        } else if (!state.contains("inventory")) {
            throw Error("INVALID_INVENTORY");
        } else if (action == "equipment.enhance") {
            enhance(state, item, type);
        } else {
            if (item.at("locked") == true) throw Error("EQUIPMENT_LOCKED");
            if (item.at("avatarId") != 0) throw Error("EQUIPMENT_IN_USE");
            const auto& metadata = section(section(state, "gear"), "items");
            if (section(metadata, it.key()).value("favorite", false)) throw Error("EQUIPMENT_FAVORITE");
            if (!type.contains("salvage") || type.at("salvage").empty()) throw Error("SALVAGE_DISABLED");
            economy::grant(state, type.at("salvage"), rules);
            if (metadata.contains(it.key())) state.at("gear").at("items").erase(it.key());
            items.erase(it);
        }
    }
    return true;
}

} // namespace io::xiaohua::domain::equipment
