#include <io/xiaohua/domain/events.hpp>
#include <io/xiaohua/domain/world.hpp>

#include <algorithm>
#include <vector>

namespace io::xiaohua::domain::events {
namespace {

constexpr std::size_t max_bindings = 16384;
constexpr std::size_t max_per_filter = 32;

struct Source {
    std::string_view action;
    std::string_view id_field;
    std::string_view section;
    std::string_view table;
    bool trade;
};

// Only actions for which every success denotes a new transaction are eligible.
constexpr Source sources[] = {
    {"shop.buy", "id", "economy", "shop", true},
    {"craft", "id", "economy", "recipes", true},
    {"item.use", "id", "economy", "usable", true},
    {"mail.claim", "id", "", "", false},
    {"daily.claim", "", "economy", "daily", false},
    {"quest.claim", "questId", "world", "quests", false},
    {"achievement.claim", "achievementId", "world", "achievements", false},
};

const Json& section(const Json& obj, std::string_view key) {
    static const auto empty = Json::object();
    auto it = obj.find(key);
    if (it == obj.end()) return empty;
    if (!it->is_object()) throw Error("INVALID_EVENT_TABLE");
    return *it;
}

bool completed(const Json& definition, std::string_view key, const Json& records) {
    if (!definition.contains(key)) return true;
    for (const auto& id : definition.at(key)) {
        auto it = records.find(std::to_string(positive(id)));
        if (it == records.end() || !it->contains("completedAt")) return false;
    }
    return true;
}

} // namespace

Events::Events(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("events")) return;
    const auto& events = rules.at("events");
    if (!events.is_array()) throw Error("INVALID_EVENTS");
    if (events.size() > max_bindings) throw Error("TOO_MANY_EVENTS");

    for (const auto& entry : events) {
        const bool quest = entry.contains("questId");
        const bool filtered = entry.contains("id");
        if (!entry.contains("action") || !entry.at("action").is_string() ||
            quest == entry.contains("achievementId") || entry.size() != (filtered ? 3u : 2u))
            throw Error("INVALID_EVENT");
        const auto& action = entry.at("action").get_ref<const std::string&>();
        const auto source = std::ranges::find(sources, action, &Source::action);
        if (source == std::end(sources)) throw Error("UNKNOWN_EVENT_ACTION");
        if (filtered && source->id_field.empty()) throw Error("INVALID_EVENT_FILTER");
        const auto id = filtered ? positive(entry.at("id")) : 0;
        if (!source->section.empty()) {
            const auto& table = section(section(rules, source->section), source->table);
            if (table.empty() || (filtered && !table.contains(std::to_string(id))))
                throw Error("UNKNOWN_EVENT_SOURCE");
        }

        const auto group = quest ? "quests" : "achievements";
        const auto target = positive(entry.at(quest ? "questId" : "achievementId"));
        if (!section(section(rules, "world"), group).contains(std::to_string(target)))
            throw Error("UNKNOWN_EVENT_GOAL");
        if (source->table == group && id == target) throw Error("SELF_EVENT");

        auto& binding = index_[action];
        binding.id_field = source->id_field;
        binding.trade = source->trade;
        auto& goals = binding.by_id[id];
        if (!goals.insert({quest, target}).second) throw Error("DUPLICATE_EVENT");
        if (goals.size() > max_per_filter) throw Error("TOO_MANY_EVENT_GOALS");
    }

    // Check both filter kinds after indexing so rule order is immaterial.
    for (const auto& [action, binding] : index_) {
        auto any = binding.by_id.find(0);
        if (any == binding.by_id.end()) continue;
        for (const auto& [id, goals] : binding.by_id) {
            if (id == 0) continue;
            for (const auto& goal : goals) {
                if (any->second.contains(goal)) throw Error("DUPLICATE_EVENT");
            }
        }
    }
}

void Events::after(Json& state, std::string_view action, const Json& args,
                   const Json& rules, std::int64_t now) const {
    if (index_.empty()) return;
    const auto it = index_.find(action);
    if (it == index_.end()) return;
    const auto& binding = it->second;
    const auto id = binding.id_field.empty() ? 0 : positive(args.at(binding.id_field));
    const auto units = binding.trade && args.contains("count") ? number(args.at("count"), 1, 10000) : 1;

    // Evaluate all prerequisites before advancing any goal. Completing a goal
    // cannot retroactively qualify its successor for the same purchase.
    struct Update {
        Goal goal;
        std::int64_t progress;
    };
    std::vector<Update> pending;
    const auto& snapshot = section(state, "world");
    const auto collect = [&](std::int32_t filter) {
        const auto match = binding.by_id.find(filter);
        if (match == binding.by_id.end()) return;
        for (const auto& goal : match->second) {
            const auto group = goal.quest ? "quests" : "achievements";
            const auto key = std::to_string(goal.id);
            const auto& entries = section(snapshot, group);
            const auto found = entries.find(key);
            if (goal.quest && found == entries.end()) continue;
            if (found != entries.end() && found->contains("completedAt")) continue;
            const auto& definition = rules.at("world").at(group).at(key);
            if (!completed(definition, "requires", entries) ||
                !completed(definition, "requiresQuests", section(snapshot, "quests"))) continue;

            const auto current = found == entries.end() ? 0 : number(found->at("progress"));
            const auto& active = found == entries.end() ? definition : *found;
            const auto target = number(active.at("target"), 1);
            pending.push_back({goal, std::min(target, current + units)});
        }
    };
    collect(0);
    if (id != 0) collect(id);
    for (const auto& [goal, progress] : pending) {
        const Json update = {{goal.quest ? "questId" : "achievementId", goal.id}, {"progress", progress}};
        world::apply(state, goal.quest ? "quest.progress" : "achievement.progress", update, rules, now, true);
    }
}

} // namespace io::xiaohua::domain::events
