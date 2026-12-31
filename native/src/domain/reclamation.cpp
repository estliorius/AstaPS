#include <io/xiaohua/domain/reclamation.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/gear.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace io::xiaohua::domain::reclamation {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;

std::string key(const Json& id) { return std::to_string(positive(id)); }

const Json& settings(const Json& rules) {
    const auto& config = section(rules, "reclamation");
    if (config.empty()) throw Error("RECLAMATION_DISABLED");
    return config;
}

const Json& recipe(const Json& config, const std::string& type) {
    const auto& list = config.at("recipes");
    if (!list.contains(type)) throw Error("UNKNOWN_RECLAMATION_RECIPE");
    return list.at(type);
}

const Json& types(const Json& rules, const char* group) {
    return section(section(rules, group), "types");
}

bool contains(const Json& values, const Json& id) {
    return std::find(values.begin(), values.end(), id) != values.end();
}

void properties(const Json& spec, const Json& main, const Json& append) {
    positive(main);
    if (!append.is_array() || append.size() != 1) throw Error("INVALID_RECLAMATION_PROPS");
    positive(append.front());
    const auto& allowed = spec.at("properties");
    if (!contains(allowed, main) || !contains(allowed, append.front()) || main == append.front())
        throw Error("INVALID_RECLAMATION_PROPS");
}

Json attributes(const Json& state, const Json& rules, const std::string& id, const Json& item) {
    const auto& saved = section(section(section(state, "reclamation"), "items"), id);
    const auto& spec = types(rules, "gear").at(key(item.at("itemId")));
    if (saved.empty())
        return {{"itemId", item.at("itemId")}, {"main", spec.at("properties").front()}, {"append", Json::array()}};
    if (saved.at("itemId") != item.at("itemId")) throw Error("INVALID_GEAR_STATE");
    properties(spec, saved.at("main"), saved.at("append"));
    return saved;
}

const Json& available(const Json& state, const Json& rules, const std::string& id, bool resolving = false) {
    const auto& items = state.at("equipment").at("items");
    if (!items.contains(id)) throw Error("EQUIPMENT_NOT_FOUND");
    const auto& item = items.at(id);
    const auto type = key(item.at("itemId"));
    recipe(settings(rules), type);
    if (types(rules, "equipment").at(type).at("slot") != item.at("slot")) throw Error("EQUIPMENT_SLOT_CHANGED");
    if (item.at("locked") == true) throw Error("EQUIPMENT_LOCKED");
    if (item.at("avatarId") != 0) throw Error("EQUIPMENT_IN_USE");
    const auto& metadata = section(section(section(state, "gear"), "items"), id);
    gear::ranks(metadata);
    if (metadata.value("favorite", false)) throw Error("EQUIPMENT_FAVORITE");
    for (const auto& group : section(section(state, "presets"), "loadouts"))
        for (const auto& saved : group)
            if (section(saved, "items").contains(id)) throw Error("EQUIPMENT_REFERENCED");
    const auto& pending = section(section(state, "reclamation"), "pending");
    if (!resolving && !pending.empty() && key(pending.at("id")) == id) throw Error("RECLAMATION_PENDING");
    return item;
}

void schedule(const Json& config, const Json& args) {
    if (positive(args.at("scheduleId")) != config.at("scheduleId")) throw Error("RECLAMATION_SCHEDULE");
}

void quota(Json& data, const Json& config, const char* operation, std::int64_t amount, std::int64_t now) {
    const auto day = economy::period(now, "daily");
    const auto& previous = section(data, "daily");
    if (!previous.empty() && number(previous.at("period")) > day) throw Error("CLOCK_ROLLBACK");
    if (previous.empty() || previous.at("period") != day) data["daily"] = {{"period", day}};
    auto& ledger = data.at("daily");
    const auto total = number(ledger.value(operation, Json(0))) + amount;
    if (total > positive(config.at("daily").at(operation))) throw Error("RECLAMATION_LIMIT");
    ledger[operation] = total;
}

std::int64_t evaluate(Json& state, const Json& rules, const Json& list) {
    if (!list.is_array() || list.empty() || list.size() > 32) throw Error("INVALID_BATCH");
    equipment::check_state(state);
    std::set<std::string> ids;
    std::int64_t total = 0;
    for (const auto& value : list) {
        const auto id = key(value);
        if (!ids.insert(id).second) throw Error("DUPLICATE_ID");
        const auto& item = available(state, rules, id);
        total += positive(recipe(settings(rules), key(item.at("itemId"))).at("value"));
    }
    return total;
}

void remove_attributes(Json& data, const std::string& id) {
    if (data.contains("items")) data.at("items").erase(id);
}

void offer(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"scheduleId"}, {"items", "ids"});
    if (args.contains("items") == args.contains("ids")) throw Error("INVALID_FIELDS");
    const auto& config = settings(rules);
    schedule(config, args);
    std::int64_t amount = 0;
    if (args.contains("items")) {
        economy::validate_bundle(args.at("items"), rules);
        if (args.at("items") != config.at("offerItems")) throw Error("EQUIPMENT_COST_MISMATCH");
        quota(data, config, "offer", 1, now);
        economy::consume(state, config.at("offerItems"));
        amount = positive(config.at("offerCredit"));
    } else {
        const auto& list = args.at("ids");
        amount = evaluate(state, rules, list);
        quota(data, config, "offer", static_cast<std::int64_t>(list.size()), now);
        // Exchanging pieces for credit consumes the instances outright.
        // Only the separate transfer action pays ordinary salvage materials.
        for (const auto& value : list) {
            const auto id = key(value);
            state.at("equipment").at("items").erase(id);
            if (section(state, "gear").contains("items")) state.at("gear").at("items").erase(id);
            remove_attributes(data, id);
        }
    }
    const auto total = number(data.value("credit", Json(0))) + amount;
    if (total > positive(config.at("creditLimit"))) throw Error("RECLAMATION_CREDIT_LIMIT");
    data["credit"] = total;
}

void purchase(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"scheduleId", "configId", "slot", "main", "append"});
    const auto& config = settings(rules);
    schedule(config, args);
    const auto type = key(args.at("configId"));
    const auto& spec = recipe(config, type);
    if (positive(args.at("slot")) != types(rules, "equipment").at(type).at("slot")) throw Error("EQUIPMENT_SLOT_CHANGED");
    properties(types(rules, "gear").at(type), args.at("main"), args.at("append"));
    const auto remaining = number(data.value("credit", Json(0))) - positive(spec.at("credit"));
    if (remaining < 0) throw Error("INSUFFICIENT_CREDIT");
    quota(data, config, "purchase", 1, now);
    economy::consume(state, spec.at("cost"));
    // The privileged grant sees only a previously validated recipe type.
    equipment::apply(state, "equipment.grant", {{"itemId", identifier(type)}}, rules, now, true);
    const auto id = key(state.at("equipment").at("lastId"));
    if (section(data, "items").contains(id)) throw Error("INVALID_GEAR_STATE");
    data["items"][id] = {{"itemId", identifier(type)}, {"main", args.at("main")}, {"append", args.at("append")}};
    data["credit"] = remaining;
}

void dust(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"id", "append"});
    if (data.contains("pending")) throw Error("RECLAMATION_PENDING");
    equipment::check_state(state);
    const auto id = key(args.at("id"));
    const auto& item = available(state, rules, id);
    auto proposed = attributes(state, rules, id, item);
    properties(types(rules, "gear").at(key(item.at("itemId"))), proposed.at("main"), args.at("append"));
    if (proposed.at("append") == args.at("append")) throw Error("RECLAMATION_UNCHANGED");
    const auto& config = settings(rules);
    quota(data, config, "dust", 1, now);
    economy::consume(state, config.at("dustCost"));
    proposed["id"] = args.at("id");
    proposed["append"] = args.at("append");
    data["pending"] = std::move(proposed);
}

void select(Json& state, Json& data, const Json& args, const Json& rules) {
    fields(args, {"id", "useNew"});
    if (!args.at("useNew").is_boolean()) throw Error("INVALID_FIELDS");
    const auto id = key(args.at("id"));
    const auto& proposal = section(data, "pending");
    if (proposal.empty() || proposal.at("id") != args.at("id")) throw Error("RECLAMATION_NOT_PENDING");
    if (args.at("useNew").get<bool>()) {
        equipment::check_state(state);
        const auto& item = available(state, rules, id, true);
        if (item.at("itemId") != proposal.at("itemId")) throw Error("INVALID_GEAR_STATE");
        const auto& spec = types(rules, "gear").at(key(item.at("itemId")));
        properties(spec, proposal.at("main"), proposal.at("append"));
        data["items"][id] = proposal;
        data["items"][id].erase("id");
    }
    data.erase("pending");
}

void transfer(Json& state, Json& data, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"ids"});
    const auto& config = settings(rules);
    const auto& list = args.at("ids");
    const auto added = evaluate(state, rules, list);
    quota(data, config, "transfer", static_cast<std::int64_t>(list.size()), now);
    const auto old = number(data.value("exp", Json(0)));
    const auto step = positive(config.at("threshold"));
    const auto count = (added + old) / step, balance = (added + old) % step;
    const auto before = state.at("inventory");
    gear::apply(state, "gear.salvage", args, rules, now, false);
    for (const auto& id : list) remove_attributes(data, key(id));
    if (count) {
        auto bonus = Json::object();
        for (const auto& [id, units] : config.at("bonus").items()) {
            const auto total = count * positive(units);
            if (total > INT32_MAX) throw Error("STACK_LIMIT");
            bonus[id] = total;
        }
        economy::grant(state, bonus, rules);
    }
    auto paid = Json::object();
    for (const auto& [id, units] : state.at("inventory").items()) {
        const auto delta = number(units) - number(before.value(id, Json(0)));
        if (delta > 0) paid[id] = delta;
    }
    data["exp"] = balance;
    data["lastTransfer"] = {{"oldExp", old}, {"addExp", added}, {"remainExp", balance}, {"items", paid}};
}

bool matches(const Json& filter, const Json& spec, int slot, const Json& tags) {
    if (filter.empty()) return true;
    const auto& sets = filter.at("sets");
    if (!sets.empty() && !contains(sets, spec.at("setId"))) return false;
    for (const auto& line : filter.at("slots")) {
        if (line.at("slot") != slot) continue;
        if (line.at("main") != tags.at("main")) return false;
        const auto& wanted = line.at("affixes");
        return wanted.empty() || (!tags.at("append").empty() && contains(wanted, tags.at("append").front()));
    }
    return true;
}

struct Candidate {
    int id, main, score;
    bool worn;
    bool better(const Candidate& other) const {
        return std::tuple{score, worn, -id} > std::tuple{other.score, other.worn, -other.id};
    }
};

void equip(Json& state, Json& data, const Json& args, const Json& rules) {
    fields(args, {"avatarId"});
    const auto avatar = positive(args.at("avatarId"));
    const auto choices = recommend(state, rules, avatar);
    auto ids = Json::array();
    for (const auto& choice : choices) ids.push_back(choice.at("id"));
    Json proposal{{"avatarId", avatar}, {"ids", ids}};
    auto result = equipment::loadout(state, proposal, rules);
    state.at("equipment").swap(result);
    data["lastRecommendation"] = std::move(proposal);
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "reclamation");
    if (config.empty()) return;
    fields(config, {"scheduleId", "offerItems", "offerCredit", "creditLimit", "dustCost", "daily",
                    "threshold", "bonus", "recipes"});
    positive(config.at("scheduleId"));
    const auto capacity = number(config.at("creditLimit"), 1, 1000000);
    number(config.at("offerCredit"), 1, capacity);
    number(config.at("threshold"), 1, 1000000);
    for (auto name : {"offerItems", "bonus", "dustCost"}) economy::validate_bundle(config.at(name), rules);
    if (config.at("offerItems").size() > 32) throw Error("INVALID_BATCH");
    fields(config.at("daily"), {"offer", "purchase", "dust", "transfer"});
    for (const auto& limit : config.at("daily")) number(limit, 1, 1000);
    const auto& recipes = section(config, "recipes");
    if (recipes.empty() || recipes.size() > 128) throw Error("INVALID_RECLAMATION_RECIPE");
    std::set<int> slots;
    for (const auto& [id, spec] : recipes.items()) {
        identifier(id);
        fields(spec, {"name", "credit", "cost", "value"});
        text(spec.at("name"), 64);
        const auto price = number(spec.at("credit"), 2, capacity);
        // A newly made artifact can never pay for its own replacement.
        number(spec.at("value"), 1, price - 1);
        economy::validate_bundle(spec.at("cost"), rules);
        const auto& type = section(types(rules, "equipment"), id);
        const auto& gear_type = section(types(rules, "gear"), id);
        if (!type.contains("salvage") || gear_type.value("kind", "") != "artifact" ||
            gear_type.at("properties").size() < 2) throw Error("INVALID_RECLAMATION_RECIPE");
        slots.insert(positive(type.at("slot")));
    }
    if (slots.size() > 32) throw Error("INVALID_RECLAMATION_RECIPE");
}

Json catalog(const Json& rules) {
    return section(rules, "reclamation");
}

Json recommend(const Json& state, const Json& source, std::int32_t avatar_id) {
    const auto& config = settings(source);
    const auto avatar = std::to_string(avatar_id);
    if (!section(section(state, "world"), "avatars").contains(avatar)) throw Error("AVATAR_NOT_OWNED");
    const auto& gear_data = section(state, "gear");
    const auto& filter = section(section(gear_data, "filters"), avatar);
    const auto& pending = section(section(state, "reclamation"), "pending");
    std::map<int, std::map<int, Candidate>> candidates;
    std::set<int> retained;
    for (const auto& [id, item] : section(section(state, "equipment"), "items").items()) {
        const auto owner = number(item.at("avatarId"));
        if (owner && owner != avatar_id) continue;
        const auto slot = positive(item.at("slot"));
        const auto type = key(item.at("itemId"));
        if (!config.at("recipes").contains(type) || types(source, "equipment").at(type).at("slot") != slot ||
            (!pending.empty() && key(pending.at("id")) == id)) {
            if (owner) retained.insert(slot);
            continue;
        }
        const auto tags = attributes(state, source, id, item);
        if (!matches(filter, types(source, "gear").at(type), slot, tags)) continue;
        const auto rank = gear::ranks(section(section(gear_data, "items"), id));
        const auto score = static_cast<int>(number(item.at("level"), 1, 255) * 2 + rank.promotion);
        Candidate candidate{identifier(id), positive(tags.at("main")), score, owner != 0};
        auto& choices = candidates[slot];
        const auto current = choices.find(candidate.main);
        if (current == choices.end() || candidate.better(current->second))
            choices.insert_or_assign(candidate.main, candidate);
    }
    auto result = Json::array();
    for (const auto& [slot, choices] : candidates) {
        if (retained.contains(slot)) continue;
        std::vector<Candidate> order;
        int total = 0;
        for (const auto& [main, entry] : choices) {
            total += entry.score;
            order.push_back(entry);
        }
        std::sort(order.begin(), order.end(), [](const Candidate& a, const Candidate& b) { return a.better(b); });
        int remainder = 1000;
        auto weights = Json::array();
        for (const auto& entry : order) {
            const auto share = entry.score * 1000 / total;
            remainder -= share;
            weights.push_back({{"main", entry.main}, {"permillage", share}});
        }
        for (int i = 0; i < remainder; ++i) {
            auto& value = weights.at(static_cast<std::size_t>(i)).at("permillage");
            value = value.get<int>() + 1;
        }
        result.push_back({{"slot", slot}, {"id", order.front().id}, {"weights", weights}});
    }
    if (result.empty()) throw Error("NO_RECOMMENDATION");
    return result;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "reclamation.offer" && action != "reclamation.purchase" && action != "reclamation.dust" &&
        action != "reclamation.select" && action != "reclamation.transfer" && action != "reclamation.equip")
        return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    settings(rules);
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (number(section(state, "reclamation").value("lastAt", Json(0)), 0, last_second) > now)
        throw Error("CLOCK_ROLLBACK");
    if (!state.contains("inventory") || !state.at("inventory").is_object()) throw Error("INVALID_INVENTORY");
    auto next = state;
    auto& data = next["reclamation"];
    data["lastAt"] = now;
    if (action == "reclamation.offer") offer(next, data, args, rules, now);
    else if (action == "reclamation.purchase") purchase(next, data, args, rules, now);
    else if (action == "reclamation.dust") dust(next, data, args, rules, now);
    else if (action == "reclamation.select") select(next, data, args, rules);
    else if (action == "reclamation.transfer") transfer(next, data, args, rules, now);
    else equip(next, data, args, rules);
    state.swap(next);
    return true;
}

void after(Json& state, std::string_view action, const Json& rules, std::int64_t, const Json& args) {
    if (action != "gear.salvage" && action != "equipment.salvage") return;
    const auto& recipes = section(section(rules, "reclamation"), "recipes");
    if (!recipes.empty() && !args.empty()) {
        // A pre-existing stale loadout must not block unrelated operations.
        // Inspect only the instances this staged legacy action consumed.
        auto verify = [&](const Json& value) {
            const auto id = key(value);
            for (const auto& group : section(section(state, "presets"), "loadouts")) {
                for (const auto& plan : group) {
                    const auto& item = section(section(plan, "items"), id);
                    if (!item.empty() && recipes.contains(key(item.at("itemId")))) throw Error("EQUIPMENT_REFERENCED");
                }
            }
        };
        if (action == "equipment.salvage") verify(args.at("id"));
        else for (const auto& value : args.at("ids")) verify(value);
    }
    if (!state.contains("reclamation")) return;
    auto& data = state.at("reclamation");
    const auto& items = section(section(state, "equipment"), "items");
    const auto& pending = section(data, "pending");
    if (!pending.empty() && !items.contains(key(pending.at("id")))) {
        if (!section(rules, "reclamation").empty()) throw Error("RECLAMATION_PENDING");
        data.erase("pending");
    }
    if (data.contains("items")) {
        auto& saved = data.at("items");
        for (auto it = saved.begin(); it != saved.end();) {
            if (!items.contains(it.key())) it = saved.erase(it);
            else ++it;
        }
    }
}
} // namespace io::xiaohua::domain::reclamation
