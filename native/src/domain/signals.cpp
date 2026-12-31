#include <io/xiaohua/domain/signals.hpp>
#include "scene_hooks.hpp"

namespace io::xiaohua::domain {
SignalSources::SignalSources(const Json& rules) {
    using rule_data::section;
    const auto& economy = section(rules, "economy");
    const auto& world = section(rules, "world");
    add("shop.buy", section(economy, "shop"));
    add("craft", section(economy, "recipes"));
    add("item.use", section(economy, "usable"));
    if (economy.contains("daily")) ids_["daily.claim"].insert(1);
    add("exchange.buy", section(section(rules, "exchange"), "goods"));
    add("story.claim", section(rules, "stories"));
    add("quest.claim", section(world, "quests"));
    add("achievement.claim", section(world, "achievements"));
    add("bargain.complete", section(rules, "bargains"));
    add("device.activate", section(rules, "devices"));
    add("beacons.pass", section(section(rules, "beacons"), "courses"));
    add("sculpture.build", section(section(rules, "sculpture"), "models"));
    add("fireworks.launch", section(section(rules, "fireworks"), "schemes"));
    add("transit.arrive", section(section(rules, "transit"), "stations"));
    add("field.clear", section(rules, "field"));
    const auto& lamps = section(rules, "resonance");
    auto has = [&](const char* school) {
        return std::ranges::any_of(lamps, [&](const auto& item) { return item.value("school", "") == school; });
    };
    const bool pair = has("ember") && has("frost");
    for (const auto* signal : {"field.react", "field.chain"}) {
        if (pair) add(signal, section(rules, "field"));
        else ids_.try_emplace(signal);
    }
    add("combat.win", section(section(rules, "combat"), "encounters"));
    add("dungeon.clear", section(rules, "dungeons"));
    auto& synchronized = ids_["raid.perfect"];
    for (const auto& [id, spec] : section(rules, "dungeons").items())
        if (spec.contains("raid")) synchronized.insert(identifier(id));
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
        for (const auto& event : io::xiaohua::domain::scenes::hooks) {
            for (const auto& steps : section(scene, event.name)) flags(steps);
        }
    }
}

bool SignalSources::once(std::string_view signal, std::int32_t id) const {
    return signal == "beacons.pass" || signal == "sculpture.build" || signal == "fireworks.launch" ||
           signal == "transit.arrive" || signal == "device.activate" || signal == "bargain.complete" || signal == "scene.flag" ||
           signal == "story.claim" || signal == "quest.claim" || signal == "achievement.claim" ||
           (signal == "scene.interact" && single_entities_.contains(id));
}

void SignalSources::add(std::string_view signal, const Json& table) {
    auto& entries = ids_[signal];
    for (const auto& [id, ignored] : table.items()) entries.insert(identifier(id));
}

void SignalSources::flags(const Json& steps) {
    for (const auto& step : steps) {
        if (step.contains("op") && step.at("op") == "flag" && step.contains("flagId"))
            ids_["scene.flag"].insert(positive(step.at("flagId")));
        if (step.contains("op") && step.at("op") == "quest") {
            for (const auto* branch : {"then", "else"})
                if (step.contains(branch)) flags(step.at(branch));
        }
    }
}
} // namespace io::xiaohua::domain
