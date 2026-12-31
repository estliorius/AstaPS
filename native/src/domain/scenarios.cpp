#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::domain::scenes {
using rule_data::fields;
using rule_data::section;

Json expand_scenarios(Json rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("scenarios")) return rules;
    const auto& packs = section(rules, "scenarios");
    if (packs.size() > 128) throw Error("TOO_MANY_SCENARIOS");
    for (const auto& [story_key, bundle] : packs.items()) {
        const auto story_id = identifier(story_key);
        fields(bundle, {"story", "sceneId", "actors"});
        if (section(rules, "stories").contains(story_key)) throw Error("DUPLICATE_STORY");
        const auto scene_key = std::to_string(positive(bundle.at("sceneId")));
        if (!section(rules, "scenes").contains(scene_key)) throw Error("UNKNOWN_SCENE");
        auto& scene = rules.at("scenes").at(scene_key);
        if (!scene.contains("entities")) throw Error("MISSING_FIELD");
        const auto& actors = section(bundle, "actors");
        if (actors.empty() || actors.size() > 32) throw Error("INVALID_SCENARIO_ACTORS");
        for (const auto& [key, actor] : actors.items()) {
            identifier(key);
            fields(actor, {"stageId", "entity"});
            if (section(scene, "entities").contains(key)) throw Error("DUPLICATE_SCENE_ENTITY");
            auto entity = section(actor, "entity");
            if (entity.contains("storyRole")) throw Error("ACTOR_MISMATCH");
            entity["storyRole"] = {{"storyId", story_id}, {"stageId", positive(actor.at("stageId"))}};
            scene.at("entities")[key] = std::move(entity);
        }
        rules["stories"][story_key] = bundle.at("story");
    }
    rules.erase("scenarios");
    return rules;
}
} // namespace io::xiaohua::domain::scenes
