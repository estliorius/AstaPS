#include <io/xiaohua/domain/presets.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <algorithm>
#include <map>

namespace io::xiaohua::domain::presets {
namespace {
using rule_data::fields;
using rule_data::section;
using Ids = std::set<int>;

const Json& types(const Json& rules, std::string_view group) {
    return section(section(rules, group), "types");
}

std::string index_key(const Json& args) {
    return std::to_string(number(args.at("index"), 1, 8));
}

bool same_item(const Json& items, const std::string& key, const Json& saved) {
    const auto it = items.find(key);
    return it != items.end() && it->at("itemId") == saved.at("itemId") && it->at("slot") == saved.at("slot");
}

void loadout(Json& state, Json& prefs, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    const bool save = action == "presets.save";
    if (save) fields(args, {"avatarId", "index", "name"}, {"ids"});
    else fields(args, {"avatarId", "index"});
    const auto avatar = positive(args.at("avatarId"));
    const auto key = std::to_string(avatar);
    const auto index = index_key(args);
    const auto& history = section(prefs, "loadouts");
    const auto& group = section(history, key);
    if (!save && !group.contains(index)) throw Error("UNKNOWN_LOADOUT");
    if (action == "presets.delete") {
        prefs["loadouts"][key].erase(index);
        if (group.empty()) prefs["loadouts"].erase(key);
        return;
    }

    const auto& items = section(section(state, "equipment"), "items");
    if (!save) {
        const auto& record = group.at(index);
        const auto& snapshots = section(record, "items");
        for (const auto& value : record.at("ids")) {
            const auto id = std::to_string(positive(value));
            if (!snapshots.contains(id) || !same_item(items, id, snapshots.at(id))) throw Error("STALE_LOADOUT");
        }
        auto proposed = equipment::loadout(state, {{"avatarId", avatar}, {"ids", record.at("ids")}}, rules);
        state.at("equipment").swap(proposed);
        return;
    }

    const auto name = text(args.at("name"), 32);
    if (!history.contains(key) && history.size() >= 128) throw Error("GEAR_PREFERENCES_FULL");
    Json ids = Json::array();
    if (args.contains("ids")) ids = args.at("ids");
    else {
        equipment::check_state(state);
        for (const auto& [id, item] : items.items())
            if (item.at("avatarId") == avatar) ids.push_back(identifier(id));
    }
    // Validate the full swap, but pin only identity. Level, rank and owner
    // must come from the live instance on every subsequent use.
    equipment::loadout(state, {{"avatarId", avatar}, {"ids", ids}}, rules);
    Json snapshots = Json::object();
    for (const auto& value : ids) {
        const auto id = std::to_string(positive(value));
        const auto& item = items.at(id);
        snapshots[id] = {{"itemId", item.at("itemId")}, {"slot", item.at("slot")}};
    }
    prefs["loadouts"][key][index] = {{"name", name}, {"ids", std::move(ids)},
                                      {"items", std::move(snapshots)}, {"savedAt", now}};
}

Ids properties(const Json& list) {
    if (!list.is_array() || list.size() > 16) throw Error("INVALID_LOCK_SCHEME");
    Ids ids;
    for (const auto& id : list)
        if (!ids.insert(positive(id)).second) throw Error("INVALID_LOCK_SCHEME");
    return ids;
}

struct Criteria {
    Ids main, required, optional;
    std::int64_t minimum = 0;

    bool matches(const Ids& tags) const {
        auto hits = [&](const Ids& ids) {
            return std::count_if(ids.begin(), ids.end(), [&](int id) { return tags.contains(id); });
        };
        return (main.empty() || hits(main) > 0) &&
               std::includes(tags.begin(), tags.end(), required.begin(), required.end()) && hits(optional) >= minimum;
    }
};

// Index only configured artifact types. Property IDs are static tags from
// gear.types, not values supplied by an individual instance or the caller.
using Artifacts = std::map<int, std::map<int, std::map<int, Ids>>>;

Artifacts artifacts(const Json& rules) {
    Artifacts result;
    for (const auto& [key, type] : types(rules, "gear").items()) {
        if (type.at("kind") != "artifact") continue;
        const int slot = positive(types(rules, "equipment").at(key).at("slot"));
        result[positive(type.at("setId"))][slot][identifier(key)] = properties(type.at("properties"));
    }
    return result;
}

void select_types(const Artifacts& catalog, const Json& args, Ids& selected) {
    const int set_id = positive(args.at("setId"));
    if (!catalog.contains(set_id)) throw Error("UNKNOWN_GEAR_SET");
    const auto& slots = catalog.at(set_id);
    std::map<int, Criteria> filters;
    for (const char* key : {"main", "append"}) {
        const auto& rows = args.at(key);
        if (!rows.is_array() || rows.size() > 16) throw Error("INVALID_LOCK_SCHEME");
        const bool primary = std::string_view(key) == "main";
        Ids seen;
        for (const auto& row : rows) {
            if (primary) fields(row, {"slot", "properties"});
            else fields(row, {"slot", "required", "optional", "minimum"});
            const int slot = positive(row.at("slot"));
            if (!slots.contains(slot) || !seen.insert(slot).second) throw Error("INVALID_LOCK_SCHEME");
            auto& filter = filters[slot];
            if (primary) {
                filter.main = properties(row.at("properties"));
                if (filter.main.empty()) throw Error("INVALID_LOCK_SCHEME");
            } else {
                filter.required = properties(row.at("required"));
                filter.optional = properties(row.at("optional"));
                filter.minimum = number(row.at("minimum"), 0, filter.optional.size());
                if (!filter.minimum && filter.required.empty()) throw Error("INVALID_LOCK_SCHEME");
            }
        }
    }
    if (filters.empty()) throw Error("INVALID_LOCK_SCHEME");
    for (const auto& [slot, filter] : filters) {
        Ids available, requested;
        bool feasible = false;
        for (const auto& [type, tags] : slots.at(slot)) {
            available.insert(tags.begin(), tags.end());
            if (filter.matches(tags)) {
                feasible = true;
                selected.insert(type);
            }
        }
        if (!feasible) throw Error("INVALID_LOCK_SCHEME");
        for (const auto* list : {&filter.main, &filter.required, &filter.optional})
            for (int tag : *list)
                if (!available.contains(tag) || !requested.insert(tag).second) throw Error("INVALID_LOCK_SCHEME");
    }
}

void preference(Json& prefs, std::string_view action, const Json& args, const Json& rules) {
    if (action == "presets.option" || action == "presets.default") {
        const bool option = action == "presets.option";
        const char* field = option ? "optionId" : "setId";
        fields(args, {field, "enabled"});
        const int id = positive(args.at(field));
        if (!args.at("enabled").is_boolean() || (option && id > 4)) throw Error("INVALID_LOCK_OPTION");
        if (!option && !artifact_sets(rules).contains(id)) throw Error("UNKNOWN_GEAR_SET");
        const auto key = std::to_string(id);
        const char* list = option ? "options" : "disabledSets";
        const auto& saved = section(prefs, list);
        if (args.at("enabled") == option) {
            if (!saved.contains(key) && saved.size() >= 128) throw Error("GEAR_PREFERENCES_FULL");
            prefs[list][key] = true;
        } else if (saved.contains(key)) prefs[list].erase(key);
    } else if (action == "presets.filter") {
        fields(args, {"slots"});
        const auto& slots = args.at("slots");
        if (!slots.is_object() || slots.size() > 32) throw Error("INVALID_LOCK_FILTER");
        Ids known;
        for (const auto& type : types(rules, "equipment")) known.insert(positive(type.at("slot")));
        for (const auto& [slot, mode] : slots.items()) {
            if (!known.contains(identifier(slot))) throw Error("INVALID_LOCK_FILTER");
            number(mode, 1, 3);
        }
        prefs["filters"] = slots;
    } else {
        const bool remove = action == "presets.scheme.delete";
        if (remove) fields(args, {"setId", "index"});
        else fields(args, {"setId", "index", "main", "append"});
        const auto key = std::to_string(positive(args.at("setId")));
        const auto index = index_key(args);
        const auto& schemes = section(prefs, "schemes");
        const auto& group = section(schemes, key);
        if (remove) {
            if (!group.contains(index)) throw Error("UNKNOWN_LOCK_SCHEME");
            prefs["schemes"][key].erase(index);
            if (group.empty()) prefs["schemes"].erase(key);
        } else {
            if (!schemes.contains(key) && schemes.size() >= 32) throw Error("GEAR_PREFERENCES_FULL");
            Ids selected;
            select_types(artifacts(rules), args, selected);
            prefs["schemes"][key][index] = args;
        }
    }
}

void protect(Json& state, const Json& prefs, const Json& rules) {
    const auto& options = section(prefs, "options");
    const auto& schemes = section(prefs, "schemes");
    if (options.empty() && schemes.empty()) throw Error("NO_LOCK_POLICY");
    equipment::check_state(state);
    const auto& items = state.at("equipment").at("items");
    const auto& metadata = section(section(state, "gear"), "items");
    const auto& disabled = section(prefs, "disabledSets");
    const auto& filters = section(prefs, "filters");
    Ids referenced, custom;
    if (options.contains("3")) {
        for (const auto& group : section(prefs, "loadouts"))
            for (const auto& record : group)
                for (const auto& [id, snapshot] : section(record, "items").items())
                    if (same_item(items, id, snapshot)) referenced.insert(identifier(id));
    }
    if (!schemes.empty()) {
        const auto catalog = artifacts(rules);
        for (const auto& group : schemes)
            for (const auto& scheme : group) select_types(catalog, scheme, custom);
    }

    // Collect first. An invalid final item must not leave earlier items locked.
    Ids matches;
    for (const auto& [key, item] : items.items()) {
        if (item.at("locked") == true) continue;
        const auto slot = std::to_string(positive(item.at("slot")));
        const bool worn = item.at("avatarId") != 0;
        if (filters.contains(slot) && number(filters.at(slot), 1, 3) != (worn ? 2 : 1)) continue;
        const auto type = positive(item.at("itemId"));
        const auto id = std::to_string(type);
        const auto& base = section(types(rules, "equipment"), id);
        if (base.empty() || base.at("slot") != item.at("slot")) continue;
        const auto& spec = section(types(rules, "gear"), id);
        const bool generic = !spec.contains("setId") || !disabled.contains(std::to_string(positive(spec.at("setId"))));
        const auto& entry = section(metadata, key);
        const auto rank = gear::ranks(entry);
        const bool improved = item.at("level") != 1 || rank.promotion || rank.refinement;
        if (custom.contains(type) || (generic &&
            ((options.contains("1") && worn) || (options.contains("2") && improved) ||
             (options.contains("3") && referenced.contains(identifier(key))) ||
             (options.contains("4") && entry.value("favorite", false))))) {
            matches.insert(identifier(key));
        }
    }
    if (matches.empty()) throw Error("NO_LOCK_MATCH");
    for (int id : matches) state.at("equipment").at("items").at(std::to_string(id)).at("locked") = true;
}
} // namespace

std::set<int> artifact_sets(const Json& rules) {
    Ids result;
    for (const auto& type : types(rules, "gear"))
        if (type.at("kind") == "artifact") result.insert(positive(type.at("setId")));
    return result;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool) {
    const bool outfit = action == "presets.save" || action == "presets.use" || action == "presets.delete";
    if (!outfit && action != "presets.option" && action != "presets.default" && action != "presets.filter" &&
        action != "presets.scheme" && action != "presets.scheme.delete" && action != "presets.protect") return false;
    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    if (!state.is_object()) throw Error("INVALID_EQUIPMENT");
    auto prefs = section(state, "presets");
    if (action == "presets.protect") {
        fields(args, {});
        protect(state, prefs, rules);
        return true;
    }
    if (outfit) loadout(state, prefs, action, args, rules, now);
    else preference(prefs, action, args, rules);
    if (action != "presets.use") state["presets"] = std::move(prefs);
    return true;
}
} // namespace io::xiaohua::domain::presets
