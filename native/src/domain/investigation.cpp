#include <io/xiaohua/domain/investigation.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <set>

namespace io::xiaohua::domain::investigation {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_chapters = 32, max_goals = 16, max_subjects = 128;
constexpr std::int64_t last_second = 253402300799;

std::string key(const Json& id) { return std::to_string(positive(id)); }

void validate_source(const Json& condition, const SignalSources& sources, bool daily, int target) {
    const auto signal = text(condition.at("signal"), 32);
    const auto id = positive(condition.at("id"));
    if (!sources.contains(signal, id)) throw Error("UNKNOWN_INVESTIGATION_SOURCE");
    if ((sources.once(signal, id) && (daily || target != 1)) ||
        (daily && signal == "daily.claim" && target != 1)) throw Error("INVALID_INVESTIGATION_TARGET");
}

void validate_goal(const Json& goal, const Json& rules, const SignalSources& sources, bool daily) {
    if (goal.contains("branch")) fields(goal, {"title", "target", "rewards", "branch"}, {"requires"});
    else fields(goal, {"title", "target", "rewards", "signal", "id"}, {"requires"});
    text(goal.at("title"), 128);
    economy::validate_bundle(goal.at("rewards"), rules);
    const auto target = positive(goal.at("target"));
    if (!goal.contains("branch")) return validate_source(goal, sources, daily, target);

    const auto& branch = goal.at("branch");
    fields(branch, {"storyId", "stageId", "choices"});
    const auto& story = section(section(rules, "stories"), key(branch.at("storyId")));
    const auto& stage = section(section(story, "stages"), key(branch.at("stageId")));
    const auto& dialogue = section(stage, "choices");
    const auto& choices = section(branch, "choices");
    if (!stage.contains("type") || stage.at("type") != "dialogue" || choices.empty() ||
        choices.size() != dialogue.size()) throw Error("INVALID_INVESTIGATION_BRANCH");
    for (const auto& [id, source] : choices.items()) {
        if (!dialogue.contains(id)) throw Error("INVALID_INVESTIGATION_BRANCH");
        fields(source, {"signal", "id"});
        validate_source(source, sources, daily, target);
    }
}

void validate_chapter(const Json& chapter, const Json& rules, const SignalSources& sources, std::set<int>& ids) {
    fields(chapter, {"title", "reset", "goals", "rewards"});
    text(chapter.at("title"), 128);
    if (chapter.at("reset") != "daily" && chapter.at("reset") != "never") throw Error("INVALID_REFRESH");
    economy::validate_bundle(chapter.at("rewards"), rules);
    const auto& goals = section(chapter, "goals");
    if (goals.empty() || goals.size() > max_goals) throw Error("INVALID_INVESTIGATION_GOALS");
    std::map<int, std::set<int>> pending;
    for (const auto& [id, goal] : goals.items()) {
        const auto index = identifier(id);
        if (!ids.insert(index).second) throw Error("DUPLICATE_INVESTIGATION_GOAL");
        validate_goal(goal, rules, sources, chapter.at("reset") == "daily");
        auto& deps = pending[index];
        if (!goal.contains("requires")) continue;
        const auto& list = goal.at("requires");
        if (!list.is_array() || list.size() > goals.size()) throw Error("INVALID_PREREQUISITES");
        for (const auto& prereq : list) {
            if (!goals.contains(key(prereq)) || !deps.insert(positive(prereq)).second)
                throw Error("INVALID_PREREQUISITES");
        }
    }
    while (!pending.empty()) {
        auto ready = std::find_if(pending.begin(), pending.end(), [](const auto& node) { return node.second.empty(); });
        if (ready == pending.end()) throw Error("CYCLIC_PREREQUISITES");
        for (auto& [index, deps] : pending) deps.erase(ready->first);
        pending.erase(ready);
    }
    if (chapter.dump().size() > 24 * 1024) throw Error("INVESTIGATION_TOO_LARGE");
}

const Json& enemy(const Json& subject, const Json& rules) {
    const auto& table = section(section(rules, "combat"), "encounters");
    const auto& fight = section(table, key(subject.at("encounterId")));
    if (!fight.contains("waves") || !fight.at("waves").is_array()) throw Error("UNKNOWN_ENCOUNTER");
    const auto& waves = fight.at("waves");
    const auto& wave = waves.at(number(subject.at("wave"), 1, waves.size()) - 1);
    const auto& entry = wave.at(number(subject.at("slot"), 1, wave.size()) - 1);
    if (!entry.contains("name")) throw Error("INVALID_INVESTIGATION_MONSTER");
    return entry;
}

const Json& landmark(const Json& subject, const Json& rules) {
    const auto& scene = section(section(rules, "scenes"), key(subject.at("sceneId")));
    const auto& entity = section(section(scene, "entities"), key(subject.at("entityId")));
    if (!entity.contains("position")) throw Error("UNKNOWN_SCENE_ENTITY");
    return entity.at("position");
}

std::int64_t period(const Json& definition, std::int64_t now) {
    return economy::period(now, definition.at("reset").get_ref<const std::string&>());
}

void check_clock(const Json& investigation, std::int64_t now) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    if (investigation.contains("lastAt") && now < number(investigation.at("lastAt"), 0, last_second))
        throw Error("CLOCK_ROLLBACK");
}

// Preserve all objectives and payouts for the life of this chapter. A new
// commission day gets the latest definition and fresh progress.
Json& open(Json& investigation, const std::string& id, const Json& definition, std::int64_t now) {
    auto& chapters = investigation["chapters"];
    if (chapters.contains(id)) {
        auto& record = chapters.at(id);
        if (record.at("period") == period(record.at("definition"), now)) return record;
    } else if (chapters.size() >= max_chapters) throw Error("INVESTIGATION_HISTORY_FULL");
    auto& chapter = chapters[id];
    chapter = {{"definition", definition}, {"period", period(definition, now)}, {"startedAt", now},
               {"goals", Json::object()}, {"progress", 0}, {"target", definition.at("goals").size()}};
    for (const auto& [goal, rule] : definition.at("goals").items()) {
        chapter.at("goals")[goal] = {{"progress", 0}, {"target", rule.at("target")}};
    }
    return chapter;
}

const Json* route(const Json& goal, const Json& state) {
    if (!goal.contains("branch")) return &goal;
    const auto& branch = goal.at("branch");
    const auto& story = section(section(state, "stories"), key(branch.at("storyId")));
    const auto& choices = section(story, "choices");
    const auto choice = choices.find(key(branch.at("stageId")));
    if (choice == choices.end()) return nullptr;
    const auto& routes = branch.at("choices");
    const auto found = routes.find(key(*choice));
    return found == routes.end() ? nullptr : &*found;
}

void advance(Json& chapter, const Json& state, const Signals& events, std::int64_t now) {
    if (chapter.contains("completedAt")) return;
    auto& progress = chapter.at("goals");
    // Collect before updating. A single purchase cannot both unlock and
    // satisfy a new objective, even if the transaction carries several signals.
    std::map<std::string, int> updates;
    for (const auto& [id, goal] : chapter.at("definition").at("goals").items()) {
        if (progress.at(id).contains("completedAt")) continue;
        if (goal.contains("requires") && !std::ranges::all_of(goal.at("requires"), [&](const auto& prereq) {
                return progress.at(key(prereq)).contains("completedAt");
            })) continue;
        const auto* source = route(goal, state);
        if (!source) continue;
        for (const auto& event : events) {
            if (event.id == source->at("id") && event.type == source->at("signal").get_ref<const std::string&>())
                updates[id] = std::max(updates[id], event.amount);
        }
    }
    for (const auto& [id, amount] : updates) {
        auto& goal = progress.at(id);
        const auto target = number(goal.at("target"), 1);
        const auto value = std::min(target, number(goal.at("progress"), 0, target - 1) + amount);
        goal["progress"] = value;
        if (value < target) continue;
        goal["completedAt"] = now;
        const auto completed = number(chapter.at("progress"), 0, max_goals - 1) + 1;
        chapter["progress"] = completed;
        if (completed == chapter.at("target")) chapter["completedAt"] = now;
    }
}

void credit_win(Json& investigation, const Json& state, const Json& rules, int id, std::int64_t now) {
    const auto& combat = section(state, "combat");
    const auto& last = section(combat, "last");
    if (!last.contains("defeatedNames") || last.at("result") != "win" || last.at("encounterId") != id ||
        last.at("endedAt") != now) return;
    const auto& fallen = last.at("defeatedNames");
    const auto wins = positive(combat.at("records").at(std::to_string(id)).at("wins"));
    for (const auto& [index, subject] : section(rules.at("investigation"), "monsters").items()) {
        if (subject.at("encounterId") != id) continue;
        const auto wave = static_cast<std::size_t>(positive(subject.at("wave")) - 1);
        const auto slot = static_cast<std::size_t>(positive(subject.at("slot")) - 1);
        const auto& name = enemy(subject, rules).at("name");
        if (wave >= fallen.size() || slot >= fallen.at(wave).size() || fallen.at(wave).at(slot) != name) continue;
        auto& codex = investigation["codex"];
        if (!codex.contains(index) && codex.size() >= max_subjects) throw Error("INVESTIGATION_HISTORY_FULL");
        auto& entry = codex[index];
        if (entry.is_null()) entry = {{"defeats", 0}, {"lastWin", 0}, {"name", name}, {"encounterId", id}};
        if (entry.at("name") != name || entry.at("encounterId") != id || wins <= entry.at("lastWin")) continue;
        entry["lastWin"] = wins;
        entry["defeats"] = std::min<std::int64_t>(INT32_MAX, number(entry.at("defeats")) + 1);
    }
}

void grant(Json& state, Json& status, const Json& rewards, const Json& rules, std::int64_t now) {
    if (status.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    if (!status.contains("completedAt")) throw Error("REWARD_NOT_READY");
    economy::grant(state, rewards, rules);
    status["claimedAt"] = now;
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("investigation")) return;
    const auto& config = section(rules, "investigation");
    fields(config, {}, {"chapters", "monsters"});
    const auto& chapters = section(config, "chapters");
    const auto& monsters = section(config, "monsters");
    if (chapters.size() > max_chapters || monsters.size() > max_subjects) throw Error("INVESTIGATION_LIMIT");
    const SignalSources sources(rules);
    std::set<int> ids;
    for (const auto& [id, chapter] : chapters.items()) {
        identifier(id);
        validate_chapter(chapter, rules, sources, ids);
    }
    std::set<std::array<int, 3>> positions;
    for (const auto& [id, subject] : monsters.items()) {
        identifier(id);
        fields(subject, {"encounterId", "wave", "slot", "sceneId", "entityId"});
        enemy(subject, rules);
        landmark(subject, rules);
        if (!positions.insert({positive(subject.at("encounterId")), positive(subject.at("wave")),
                               positive(subject.at("slot"))}).second) throw Error("DUPLICATE_INVESTIGATION_MONSTER");
    }
}

Json catalog(const Json& rules) {
    auto result = section(rules, "investigation");
    if (result.contains("monsters")) {
        for (auto& subject : result.at("monsters")) {
            subject["name"] = enemy(subject, rules).at("name");
            subject["position"] = landmark(subject, rules);
        }
    }
    return result;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "investigation.refresh" && action != "investigation.claim" && action != "investigation.target")
        return false;
    const auto& saved = section(state, "investigation");
    check_clock(saved, now);
    if (action == "investigation.refresh") {
        fields(args, {});
        const auto& definitions = section(section(rules, "investigation"), "chapters");
        if (definitions.empty()) throw Error("INVESTIGATION_DISABLED");
        auto board = saved;
        for (const auto& [id, definition] : definitions.items()) open(board, id, definition, now);
        board["lastAt"] = now;
        state["investigation"] = std::move(board);
        return true;
    }
    const bool target = action == "investigation.target";
    const auto field = target ? "goalId" : "investigationId";
    fields(args, {field});
    const auto id = key(args.at(field));
    const auto& chapters = section(saved, "chapters");
    for (const auto& [chapter_id, record] : chapters.items()) {
        if (target ? !record.at("goals").contains(id) : id != chapter_id) continue;
        const auto& config = record.at("definition");
        if (record.at("period") != period(config, now)) throw Error("COMMISSION_EXPIRED");
        auto& chapter = state.at("investigation").at("chapters").at(chapter_id);
        if (target) grant(state, chapter.at("goals").at(id), config.at("goals").at(id).at("rewards"), rules, now);
        else grant(state, chapter, config.at("rewards"), rules, now);
        state.at("investigation")["lastAt"] = now;
        return true;
    }
    throw Error("REWARD_NOT_READY");
}

void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now) {
    if (signals.empty() || !rules.contains("investigation")) return;
    const auto& saved = section(state, "investigation");
    check_clock(saved, now);
    const auto& config = rules.at("investigation");
    auto next = saved;
    Signals events;
    for (const auto& event : signals) {
        if (event.amount < 1 || event.id < 1) throw Error("INVALID_INVESTIGATION_SIGNAL");
        if (event.type == "story.claim") {
            const auto id = std::to_string(event.id);
            const auto& story = section(section(state, "stories"), id);
            if (!story.contains("claimedAt") || story.at("claimedAt") != now || section(next, "storyClaims").contains(id))
                continue;
            next["storyClaims"][id] = now;
        }
        if (event.type == "combat.win" && config.contains("monsters")) credit_win(next, state, rules, event.id, now);
        events.push_back(event);
    }
    if (events.empty()) return;
    for (const auto& [id, chapter] : section(config, "chapters").items()) {
        auto& record = open(next, id, chapter, now);
        advance(record, state, events, now);
    }
    if (next != saved) {
        next["lastAt"] = now;
        state["investigation"] = std::move(next);
    }
}

} // namespace io::xiaohua::domain::investigation
