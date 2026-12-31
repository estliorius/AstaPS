#pragma once

#include <io/xiaohua/domain/rule_data.hpp>

#include <map>
#include <set>
#include <vector>

namespace io::xiaohua::domain {

// Only validated domain transitions produce these. They are local to a single
// staged action and are never populated by deserializing a client request.
struct Signal {
    std::string type;
    std::int32_t id;
    std::int32_t amount = 1;
};

using Signals = std::vector<Signal>;

// Index sources once while checking definitions. Scene markers are identified
// by their producing steps. A reference in a condition cannot create a marker.
class SignalSources {
public:
    explicit SignalSources(const Json& rules) {
        using rule_data::section;
        const auto& economy = section(rules, "economy");
        const auto& world = section(rules, "world");
        add("shop.buy", section(economy, "shop"));
        add("craft", section(economy, "recipes"));
        add("item.use", section(economy, "usable"));
        if (economy.contains("daily")) ids_["daily.claim"].insert(1);
        add("story.claim", section(rules, "stories"));
        add("quest.claim", section(world, "quests"));
        add("achievement.claim", section(world, "achievements"));
        add("field.clear", section(rules, "field"));
        add("combat.win", section(section(rules, "combat"), "encounters"));
        add("dungeon.clear", section(rules, "dungeons"));
        auto& cooperative = ids_["dungeon.coop"];
        for (const auto& [id, spec] : section(rules, "dungeons").items())
            if (spec.contains("coop")) cooperative.insert(identifier(id));
        add("tower.clear", section(section(rules, "tower"), "floors"));
        for (const auto& scene : section(world, "scenes")) add("waypoint.teleport", section(scene, "points"));

        const auto& scenes = section(rules, "scenes");
        add("scene.enter", scenes);
        for (const auto& scene : scenes) {
            const auto& entities = section(scene, "entities");
            add("scene.interact", entities);
            for (const auto& [id, entity] : entities.items()) {
                if (entity.contains("onInteract")) flags(entity.at("onInteract"));
                for (const auto& option : section(entity, "options"))
                    if (option.contains("steps")) flags(option.at("steps"));
                if (entity.contains("once")) single_entities_.insert(identifier(id));
            }
            if (scene.contains("onEnter")) flags(scene.at("onEnter"));
            if (scene.contains("zones")) {
                for (const auto& zone : scene.at("zones"))
                    for (const auto* hook : {"onEnter", "onLeave", "onComplete"})
                        if (zone.contains(hook)) flags(zone.at(hook));
            }
            for (const auto& timer : section(scene, "timers")) if (timer.contains("steps")) flags(timer.at("steps"));
            for (auto event : {"onWin", "onClear", "onFieldClear"}) {
                for (const auto& steps : section(scene, event)) flags(steps);
            }
        }
    }

    bool known(std::string_view signal) const { return ids_.contains(signal); }
    bool contains(std::string_view signal, std::int32_t id) const {
        const auto it = ids_.find(signal);
        return it != ids_.end() && it->second.contains(id);
    }
    bool once(std::string_view signal, std::int32_t id) const {
        return signal == "scene.flag" || signal == "story.claim" || signal == "quest.claim" || signal == "achievement.claim" ||
               (signal == "scene.interact" && single_entities_.contains(id));
    }

private:
    void add(std::string_view signal, const Json& table) {
        auto& entries = ids_[signal];
        for (const auto& [id, ignored] : table.items()) entries.insert(identifier(id));
    }
    void flags(const Json& steps) {
        for (const auto& step : steps) {
            if (step.contains("op") && step.at("op") == "flag" && step.contains("flagId"))
                ids_["scene.flag"].insert(positive(step.at("flagId")));
            if (step.contains("op") && step.at("op") == "quest") {
                for (const auto* branch : {"then", "else"})
                    if (step.contains(branch)) flags(step.at(branch));
            }
        }
    }

    std::map<std::string_view, std::set<std::int32_t>> ids_{
        {"daily.claim", {}}, {"scene.interact", {}}, {"scene.flag", {}}, {"waypoint.teleport", {}}};
    std::set<std::int32_t> single_entities_;
};

} // namespace io::xiaohua::domain
