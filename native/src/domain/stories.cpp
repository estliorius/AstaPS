#include <io/xiaohua/domain/stories.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include "collision.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace io::xiaohua::domain::stories {
using rule_data::fields;
using rule_data::section;

Json missing_prerequisites(const Json& state, const Json& script) {
    auto missing = Json::array();
    const auto& records = section(state, "stories");
    if (script.contains("requires")) {
        for (const auto& id : script.at("requires")) {
            const auto& prerequisite = section(records, std::to_string(positive(id)));
            if (!prerequisite.contains("completedAt")) missing.push_back(id);
        }
    }
    return missing;
}

bool in_region(const Json& state, const Json& rules, std::int32_t region) {
    const auto& scene = section(state, "scene");
    const auto& saved = section(section(scene, "regions"), std::to_string(region));
    if (!saved.value("inside", false) || !scene.contains("sceneId") || !scene.contains("position")) return false;
    // A saved entry can outlive a changed or removed zone. Recheck its current bounds.
    const auto& map = section(section(rules, "scenes"), std::to_string(positive(scene.at("sceneId"))));
    if (!map.contains("zones")) return false;
    for (const auto& zone : map.at("zones")) {
        if (!zone.contains("regionId") || zone.at("regionId") != region) continue;
        return collision::distance_squared(collision::point(scene.at("position")), collision::point(zone.at("position")))
               <= collision::square(positive(zone.at("range")));
    }
    return false;
}

const Json& current_stage(const Json& record) {
    const auto& stages = section(section(record, "script"), "stages");
    if (!record.contains("stageId")) throw Error("INVALID_STORY_STATE");
    const auto it = stages.find(std::to_string(positive(record.at("stageId"))));
    if (it == stages.end()) throw Error("INVALID_STORY_STATE");
    return *it;
}

namespace {
using Graph = std::map<std::int32_t, std::vector<std::int32_t>>;
constexpr std::size_t max_stories = 1024;
constexpr std::size_t max_active = 16;
constexpr std::size_t max_stages = 128;
constexpr std::size_t max_script_bytes = 64 * 1024;
constexpr std::int64_t last_second = 253402300799;

// For a finite DAG, every node is reachable from the start iff it is the
// only source. Prerequisites may have multiple independent roots.
void check_graph(const Graph& edges, std::int32_t start = 0) {
    std::map<std::int32_t, std::size_t> incoming;
    for (const auto& [id, targets] : edges) {
        incoming.try_emplace(id, 0);
        for (auto target : targets) {
            if (!edges.contains(target)) throw Error(start ? "UNKNOWN_STORY_STAGE" : "INVALID_PREREQUISITES");
            ++incoming[target];
        }
    }
    std::vector<std::int32_t> ready;
    for (const auto& [id, count] : incoming) {
        if (count != 0) continue;
        if (start && id != start) throw Error("UNREACHABLE_STORY_STAGE");
        ready.push_back(id);
    }
    for (std::size_t i = 0; i < ready.size(); ++i) {
        for (auto target : edges.at(ready[i])) {
            if (--incoming.at(target) == 0) ready.push_back(target);
        }
    }
    if (ready.size() != edges.size()) throw Error(start ? "CYCLIC_STORY" : "CYCLIC_PREREQUISITES");
}

// Entering a branch is irreversible. Even an optional branch would trap the
// player if the required dungeon unlocks only after this story or a successor.
void check_dungeon_gates(const Json& rules, const Graph& prerequisites) {
    std::map<std::int32_t, std::set<std::int32_t>> gates;
    const auto& dungeons = section(rules, "dungeons");
    if (dungeons.empty()) return;
    for (const auto& [story, script] : rules.at("stories").items()) {
        for (const auto& stage : script.at("stages")) {
            if (!stage.contains("signal") ||
                (stage.at("signal") != "dungeon.clear" && stage.at("signal") != "dungeon.coop" &&
                 stage.at("signal") != "raid.perfect")) continue;
            const auto& dungeon = dungeons.at(std::to_string(positive(stage.at("id"))));
            if (dungeon.contains("requiresStory"))
                gates[positive(dungeon.at("requiresStory"))].insert(identifier(story));
        }
    }
    for (const auto& [gate, waiting] : gates) {
        std::vector<std::int32_t> pending{gate};
        std::set<std::int32_t> seen;
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            if (!seen.insert(id).second) continue;
            if (waiting.contains(id)) throw Error("CYCLIC_STORY_DUNGEON");
            const auto it = prerequisites.find(id);
            if (it == prerequisites.end()) throw Error("UNKNOWN_STORY");
            pending.insert(pending.end(), it->second.begin(), it->second.end());
        }
    }
}

void check_stage(const Json& stage, std::vector<std::int32_t>& targets, const Json& rules,
                 const SignalSources& sources, const std::set<std::int32_t>& regions) {
    if (!stage.contains("type") || !stage.contains("text")) throw Error("MISSING_FIELD");
    text(stage.at("text"), 1024);
    const auto& type = stage.at("type");
    if (type == "objective") {
        fields(stage, {"type", "text", "signal", "id", "target", "next"}, {"retroactive"});
        const auto signal = text(stage.at("signal"), 32);
        if (!sources.known(signal)) throw Error("UNKNOWN_STORY_SIGNAL");
        const auto id = positive(stage.at("id"));
        if (!sources.contains(signal, id)) throw Error("UNKNOWN_STORY_SOURCE");
        const auto target = positive(stage.at("target"));
        if (sources.once(signal, id) && target != 1) throw Error("INVALID_STORY_TARGET");
        if (stage.contains("retroactive") && !stage.at("retroactive").is_boolean())
            throw Error("INVALID_STORY_HISTORY");
        const bool historical = signal == "beacons.pass" || signal == "fireworks.launch" || signal == "sculpture.build" ||
                                signal == "transit.arrive" || signal == "scene.enter" || signal == "scene.interact" ||
                                signal == "scene.flag" || signal == "device.activate" || signal == "bargain.complete";
        if (stage.value("retroactive", false) && (target != 1 || !historical))
            throw Error("INVALID_STORY_HISTORY");
        targets.push_back(positive(stage.at("next")));
    } else if (type == "interlude") {
        fields(stage, {"type", "text", "cutsceneId", "lines", "minSeconds", "next"});
        positive(stage.at("cutsceneId"));
        number(stage.at("minSeconds"), 0, 300);
        const auto& lines = stage.at("lines");
        if (!lines.is_array() || lines.empty() || lines.size() > 32) throw Error("INVALID_INTERLUDE");
        for (const auto& line : lines) {
            fields(line, {"speaker", "text"});
            text(line.at("speaker"), 64);
            text(line.at("text"), 512);
        }
        targets.push_back(positive(stage.at("next")));
    } else if (type == "delivery") {
        fields(stage, {"type", "text", "cost", "next"}, {"regionId"});
        economy::validate_bundle(stage.at("cost"), rules);
        if (stage.contains("regionId") && !regions.contains(positive(stage.at("regionId"))))
            throw Error("UNKNOWN_STORY_REGION");
        targets.push_back(positive(stage.at("next")));
    } else if (type == "dialogue") {
        fields(stage, {"type", "text", "speaker", "choices"});
        text(stage.at("speaker"), 64);
        const auto& choices = section(stage, "choices");
        if (choices.empty() || choices.size() > 16) throw Error("INVALID_STORY_CHOICES");
        for (const auto& [id, choice] : choices.items()) {
            identifier(id);
            fields(choice, {"text", "next"});
            text(choice.at("text"), 256);
            targets.push_back(positive(choice.at("next")));
        }
    } else if (type == "ending") {
        fields(stage, {"type", "text"}, {"rewards"});
        economy::validate_bundle(section(stage, "rewards"), rules, true);
    } else {
        throw Error("INVALID_STORY_STAGE");
    }
}

void start(Json& state, const std::string& key, const Json& rules, std::int64_t now) {
    const auto& records = section(state, "stories");
    if (records.contains(key)) return;
    const auto& scripts = section(rules, "stories");
    if (!scripts.contains(key)) throw Error("UNKNOWN_STORY");
    const auto& script = scripts.at(key);
    if (!missing_prerequisites(state, script).empty()) throw Error("PREREQUISITE_NOT_MET");
    if (records.size() >= max_stories) throw Error("TOO_MANY_STORIES");
    std::size_t active = 0;
    for (const auto& record : records) {
        if (!record.contains("completedAt") && ++active >= max_active) throw Error("TOO_MANY_ACTIVE_STORIES");
    }
    // A rule reload must never reinterpret a saved branch or alter its payout.
    state["stories"][key] = {{"startedAt", now}, {"stageStartedAt", now},
                             {"stageId", script.at("start")}, {"progress", 0},
                             {"choices", Json::object()}, {"script", script}};
}

void advance(Json& record, std::int32_t next, std::int64_t now) {
    record["stageId"] = next;
    record["stageStartedAt"] = now;
    record["progress"] = 0;
    const auto& stage = current_stage(record);
    if (stage.at("type") != "ending") return;
    record["completedAt"] = now;
    record["title"] = record.at("script").at("title");
    record["ending"] = stage.at("text");
    record["pendingRewards"] = section(stage, "rewards");
    record.erase("script");
}

bool matches(const Signal& signal, const Json& stage) {
    return signal.type == stage.at("signal").get_ref<const std::string&>() && signal.id == stage.at("id");
}

// Check durable scene facts only when the author explicitly enabled history.
// Exclude this action's signals: a single interaction may also set flags.
void check_history(const Json& state, Json& record, std::int64_t now, const Signals& emitted = {}) {
    const auto& scene = section(state, "scene");
    for (std::size_t i = 0; i < max_stages; ++i) {
        if (record.contains("completedAt")) return;
        const auto& stage = current_stage(record);
        if (!stage.value("retroactive", false)) return;
        if (std::any_of(emitted.begin(), emitted.end(), [&](const auto& s) { return matches(s, stage); })) return;
        const auto& signal = stage.at("signal");
        const auto key = std::to_string(positive(stage.at("id")));
        if (signal == "bargain.complete") {
            const auto& deal = section(section(section(state, "bargains"), "records"), key);
            if (!deal.contains("completedAt") || number(deal.at("completedAt"), 0, last_second) > now) return;
        } else if (signal == "beacons.pass") {
            const auto& ledger = section(section(state, "beacons"), "passed");
            if (!ledger.contains(key) || number(ledger.at(key), 0, last_second) > now) return;
        } else if (signal == "sculpture.build") {
            const auto& ledger = section(section(state, "sculpture"), "built");
            if (!ledger.contains(key) || number(ledger.at(key), 0, last_second) > now) return;
        } else if (signal == "fireworks.launch") {
            const auto& record = section(section(section(state, "fireworks"), "records"), key);
            if (!record.contains("firstAt") || number(record.at("firstAt"), 0, last_second) > now) return;
        } else if (signal == "transit.arrive") {
            const auto& ledger = section(section(state, "transit"), "arrived");
            if (!ledger.contains(key) || number(ledger.at(key), 0, last_second) > now) return;
        } else if (signal == "device.activate") {
            const auto& ledger = section(section(state, "devices"), "activated");
            if (!ledger.contains(key) || number(ledger.at(key), 0, last_second) > now) return;
        } else if (signal == "scene.enter") {
            if (!scene.contains("sceneId") || scene.at("sceneId") != stage.at("id")) return;
        } else if (signal == "scene.interact") {
            const auto& entity = section(section(scene, "entities"), key);
            if (!entity.contains("usedAt") || number(entity.at("usedAt"), 0, last_second) == 0) return;
        } else if (signal == "scene.flag") {
            const auto& flags = section(scene, "flags");
            if (!flags.contains(key) || flags.at(key) != true) return;
        } else {
            throw Error("INVALID_STORY_HISTORY");
        }
        advance(record, positive(stage.at("next")), now);
    }
    throw Error("INVALID_STORY_STATE");
}

void choose(Json& record, const Json& args, std::int64_t now) {
    const auto stage_id = positive(args.at("stageId"));
    const auto choice_id = positive(args.at("choiceId"));
    if (record.contains("completedAt") || record.at("stageId") != stage_id) throw Error("STALE_STORY_STAGE");
    const auto& stage = current_stage(record);
    if (stage.at("type") != "dialogue") throw Error("NOT_STORY_DIALOGUE");
    const auto& choices = stage.at("choices");
    const auto choice = choices.find(std::to_string(choice_id));
    if (choice == choices.end()) throw Error("UNKNOWN_STORY_CHOICE");
    record.at("choices")[std::to_string(stage_id)] = choice_id;
    advance(record, positive(choice->at("next")), now);
}

void continue_story(Json& record, const Json& args, std::int64_t now) {
    if (record.contains("completedAt") || record.at("stageId") != positive(args.at("stageId")))
        throw Error("STALE_STORY_STAGE");
    const auto& stage = current_stage(record);
    if (stage.at("type") != "interlude") throw Error("NOT_AN_INTERLUDE");
    const auto opened = number(record.at("stageStartedAt"), 0, last_second);
    if (opened > now) throw Error("CLOCK_ROLLBACK");
    if (now - opened < number(stage.at("minSeconds"), 0, 300)) throw Error("INTERLUDE_NOT_READY");
    advance(record, positive(stage.at("next")), now);
}

void deliver(Json& state, Json& record, const Json& args, const Json& rules, std::int64_t now) {
    const auto stage_id = positive(args.at("stageId"));
    if (record.contains("completedAt") || record.at("stageId") != stage_id) throw Error("STALE_STORY_STAGE");
    const auto& stage = current_stage(record);
    if (stage.at("type") != "delivery") throw Error("NOT_STORY_DELIVERY");
    if (stage.contains("regionId") && !in_region(state, rules, positive(stage.at("regionId"))))
        throw Error("STORY_REGION_REQUIRED");
    // Never debit a client-defined bundle. The request only confirms the saved offer.
    const auto& cost = stage.at("cost");
    economy::validate_bundle(args.at("items"), Json::object());
    if (args.at("items") != cost) throw Error("STORY_COST_MISMATCH");
    economy::consume(state, cost);
    advance(record, positive(stage.at("next")), now);
}

void claim(Json& state, Json& record, const Json& rules, std::int64_t now) {
    if (record.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    if (!record.contains("completedAt") || !record.contains("pendingRewards")) throw Error("REWARD_NOT_READY");
    economy::grant(state, record.at("pendingRewards"), rules);
    record.erase("pendingRewards");
    record["claimedAt"] = now;
}

} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& scripts = section(rules, "stories");
    if (scripts.size() > max_stories) throw Error("TOO_MANY_STORIES");
    if (scripts.empty()) return;
    const SignalSources sources(rules);
    std::set<std::int32_t> regions, interludes;
    for (const auto& scene : section(rules, "scenes")) {
        if (!scene.contains("zones")) continue;
        for (const auto& zone : scene.at("zones"))
            if (zone.contains("regionId")) regions.insert(positive(zone.at("regionId")));
    }
    Graph prerequisites;
    for (const auto& [id, script] : scripts.items()) {
        auto& dependencies = prerequisites[identifier(id)];
        fields(script, {"title", "start", "stages"}, {"requires"});
        text(script.at("title"), 128);
        if (script.contains("requires")) {
            const auto& list = script.at("requires");
            if (!list.is_array() || list.size() > 16) throw Error("INVALID_PREREQUISITES");
            std::set<std::int32_t> unique;
            for (const auto& item : list) {
                const auto required = positive(item);
                if (!unique.insert(required).second) throw Error("INVALID_PREREQUISITES");
                dependencies.push_back(required);
            }
        }
        const auto& stages = section(script, "stages");
        if (stages.empty() || stages.size() > max_stages) throw Error("INVALID_STORY_STAGES");
        Graph edges;
        // ItemGivingReq carries only the story ID. A retry must never pay a later stage.
        bool delivery = false;
        for (const auto& [key, stage] : stages.items()) {
            check_stage(stage, edges[identifier(key)], rules, sources, regions);
            if (stage.at("type") == "interlude" && !interludes.insert(positive(stage.at("cutsceneId"))).second)
                throw Error("DUPLICATE_INTERLUDE");
            if (stage.at("type") == "delivery") {
                if (delivery) throw Error("DUPLICATE_STORY_DELIVERY");
                delivery = true;
            }
        }
        const auto first = positive(script.at("start"));
        const auto it = stages.find(std::to_string(first));
        if (it == stages.end() || it->at("type") == "ending") throw Error("INVALID_STORY_START");
        check_graph(edges, first);
        if (script.dump().size() > max_script_bytes) throw Error("STORY_TOO_LARGE");
    }
    check_graph(prerequisites);
    check_dungeon_gates(rules, prerequisites);
}

Json catalog(const Json& rules) { return section(rules, "stories"); }

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "story.start" && action != "story.choose" && action != "story.deliver" &&
        action != "story.continue" && action != "story.claim" && action != "story.review")
        return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    if (action == "story.choose") fields(args, {"storyId", "stageId", "choiceId"});
    else if (action == "story.continue" || action == "story.review") fields(args, {"storyId", "stageId"});
    else if (action == "story.deliver") fields(args, {"storyId", "stageId", "items"});
    else fields(args, {"storyId"});
    const auto key = std::to_string(positive(args.at("storyId")));
    if (action == "story.start") start(state, key, rules, now);
    if (!section(state, "stories").contains(key)) throw Error("STORY_NOT_STARTED");
    auto& record = state.at("stories").at(key);
    if (action == "story.claim") {
        claim(state, record, rules, now);
    } else {
        if (action == "story.review") {
            const auto stage_id = positive(args.at("stageId"));
            if (record.contains("completedAt") || record.at("stageId") != stage_id) throw Error("STALE_STORY_STAGE");
            if (number(record.at("stageStartedAt"), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
            const auto& stage = current_stage(record);
            if (stage.at("type") != "objective" || !stage.value("retroactive", false))
                throw Error("NOT_STORY_HISTORY");
            // A single command can emit several one-shot facts. A separate
            // review may use those durable facts after the original command
            // has committed, without ever accepting progress from the caller.
            check_history(state, record, now);
            if (record.at("stageId") == stage_id) throw Error("STORY_HISTORY_PENDING");
            return true;
        }
        if (action == "story.choose") choose(record, args, now);
        if (action == "story.continue") continue_story(record, args, now);
        if (action == "story.deliver") deliver(state, record, args, rules, now);
        check_history(state, record, now);
    }
    return true;
}

void after(Json& state, const Signals& signals, const Json&, std::int64_t now) {
    if (signals.empty() || !state.contains("stories")) return;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    auto& records = state.at("stories");
    if (!records.is_object()) throw Error("INVALID_STORY_STATE");
    // Multiple signals from a single action can satisfy only the stage active
    // before that action. Neither extra signals nor excess units carry over.
    for (auto& record : records) {
        if (record.contains("completedAt")) continue;
        const auto& stage = current_stage(record);
        if (stage.at("type") != "objective") continue;
        const auto target = positive(stage.at("target"));
        auto progress = number(record.at("progress"), 0, target - 1);
        for (const auto& signal : signals) {
            if (!matches(signal, stage)) continue;
            if (signal.amount < 1) throw Error("INVALID_STORY_SIGNAL");
            progress += signal.amount;
            if (progress >= target) {
                advance(record, positive(stage.at("next")), now);
                check_history(state, record, now, signals);
                break;
            }
            record["progress"] = progress;
        }
    }
}

} // namespace io::xiaohua::domain::stories
