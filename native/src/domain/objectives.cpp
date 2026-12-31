#include <io/xiaohua/domain/objectives.hpp>
#include <io/xiaohua/domain/world.hpp>

#include <map>
#include <set>

namespace io::xiaohua::domain::objectives {
namespace {
using rule_data::fields;
using rule_data::section;
using std::string_view;

constexpr std::int64_t latest = 253402300799;
constexpr std::size_t max_active = 12;
constexpr std::size_t max_stages = 16;

void check_stage(const Json& stage, const SignalSources& sources, std::set<std::int32_t>& ids) {
    fields(stage, {"title", "goals"});
    text(stage.at("title"), 64);
    const auto& goals = section(stage, "goals");
    if (goals.empty() || goals.size() > 8) throw Error("INVALID_OBJECTIVES");
    std::set<std::pair<std::string, int>> unique;
    for (const auto& [key, goal] : goals.items()) {
        if (!ids.insert(identifier(key)).second) throw Error("DUPLICATE_WATCHER");
        fields(goal, {"text", "type", "signal", "id", "target"});
        text(goal.at("text"), 128);
        positive(goal.at("type"));
        const auto signal = text(goal.at("signal"), 32);
        const auto id = positive(goal.at("id"));
        number(goal.at("target"), 1, 10000);
        if (!sources.contains(signal, id)) throw Error("UNKNOWN_OBJECTIVE_SOURCE");
        // A cancelled chapter must always be restartable from the beginning.
        if (sources.once(signal, id)) throw Error("OBJECTIVE_NOT_REPEATABLE");
        if (!unique.emplace(signal, id).second) throw Error("DUPLICATE_OBJECTIVE");
    }
}

const Json& goals(const Json& record) {
    const auto stage = number(record.at("stage"), 1, max_stages);
    const auto& steps = record.at("stages");
    if (!steps.is_array() || steps.size() < static_cast<std::size_t>(stage) || steps.size() > max_stages)
        throw Error("INVALID_OBJECTIVE_STATE");
    return section(steps.at(static_cast<std::size_t>(stage - 1)), "goals");
}

void initialize(Json& record, int stage) {
    record["stage"] = stage;
    auto next = Json::object();
    for (const auto& [id, def] : goals(record).items()) {
        (void)def;
        next[id] = {{"pending", 0}, {"submitted", 0}};
    }
    record["progress"] = std::move(next);
}

void check_clock(const Json& record, std::int64_t now) {
    if (number(record.at("updatedAt"), 0, latest) > now) throw Error("CLOCK_ROLLBACK");
}

void cancel(Json& state, const Json& args, std::int64_t now) {
    fields(args, {"questId"});
    const auto key = std::to_string(positive(args.at("questId")));
    const auto& active = section(state, "objectives");
    if (!active.contains(key)) throw Error("OBJECTIVE_NOT_ACTIVE");
    check_clock(active.at(key), now);
    auto& accepted = state.at("world").at("quests");
    if (!accepted.contains(key) || accepted.at(key).contains("completedAt")) throw Error("OBJECTIVE_NOT_ACTIVE");
    accepted.erase(key);
    state.at("objectives").erase(key);
}

// Check the entire current stage against the frozen acceptance snapshot.
// Never match an old proof to a different quest if an ID has been reused.
std::string find_quest(const Json& state, const std::string& watcher) {
    std::string match;
    for (const auto& [quest, record] : section(state, "objectives").items()) {
        if (!goals(record).contains(watcher)) continue;
        if (!match.empty()) throw Error("AMBIGUOUS_WATCHER");
        match = quest;
    }
    if (match.empty()) throw Error("OBJECTIVE_NOT_ACTIVE");
    return match;
}

void submit(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"watcherId", "count"}, {"stage", "type"});
    const auto watcher = std::to_string(positive(args.at("watcherId")));
    const auto key = find_quest(state, watcher);
    auto& record = state.at("objectives").at(key);
    const auto stage = positive(record.at("stage"));
    const auto& definitions = goals(record);
    const auto& def = definitions.at(watcher);
    if (args.contains("stage") && positive(args.at("stage")) != stage) throw Error("OBJECTIVE_STAGE_MISMATCH");
    if (args.contains("type") && positive(args.at("type")) != def.at("type")) throw Error("OBJECTIVE_TYPE_MISMATCH");
    check_clock(record, now);
    auto& progress = record.at("progress");
    auto& row = progress.at(watcher);
    const auto delta = number(args.at("count"), 1, 10000);
    const auto limit = positive(def.at("target"));
    const auto sent = number(row.at("submitted"), 0, limit);
    const auto pending = number(row.at("pending"), 0, limit - sent);
    if (delta > pending) throw Error("OBJECTIVE_CREDIT_REQUIRED");
    row.at("pending") = pending - delta;
    row.at("submitted") = sent + delta;
    record.at("updatedAt") = now;
    for (const auto& [id, goal] : definitions.items())
        if (progress.at(id).at("submitted") != goal.at("target")) return;
    const auto& accepted = state.at("world").at("quests").at(key);
    if (accepted.contains("completedAt") || accepted.at("progress") != stage - 1 ||
        positive(accepted.at("target")) != static_cast<std::int32_t>(record.at("stages").size()))
        throw Error("INVALID_OBJECTIVE_STATE");
    world::apply(state, "quest.progress", {{"questId", identifier(key)}, {"progress", stage}}, rules, now, true);
    if (accepted.contains("completedAt")) state.at("objectives").erase(key);
    else initialize(record, stage + 1);
}
} // namespace

void validate(const Json& rules) {
    const auto& table = section(rules, "objectives");
    if (table.empty()) return;
    if (table.size() > 128) throw Error("TOO_MANY_OBJECTIVES");
    const auto& quests = section(section(rules, "world"), "quests");
    SignalSources sources(rules);
    std::set<std::int32_t> ids;
    for (const auto& [quest, stages] : table.items()) {
        identifier(quest);
        if (!quests.contains(quest)) throw Error("UNKNOWN_QUEST");
        if (!stages.is_array() || stages.empty() || stages.size() > max_stages ||
            stages.size() != static_cast<std::size_t>(positive(quests.at(quest).at("target"))))
            throw Error("INVALID_OBJECTIVE_STAGES");
        for (const auto& step : stages) check_stage(step, sources, ids);
        if (ids.size() > 1024) throw Error("TOO_MANY_OBJECTIVES");
    }
    if (rules.contains("events")) {
        for (const auto& event : rules.at("events"))
            if (event.contains("questId") && table.contains(std::to_string(positive(event.at("questId")))))
                throw Error("DUPLICATE_QUEST_DRIVER");
    }
}

Json catalog(const Json& rules) { return section(rules, "objectives"); }

bool managed(const Json& rules, const Json& state, const Json& quest) {
    const auto key = std::to_string(positive(quest));
    return section(rules, "objectives").contains(key) || section(state, "objectives").contains(key);
}

void accept(Json& state, const Json& quest, const Json& rules, std::int64_t now) {
    const auto& table = section(rules, "objectives");
    if (table.empty()) return;
    const auto key = std::to_string(positive(quest));
    const auto& current = section(state, "objectives");
    if (!table.contains(key) || current.contains(key)) return;
    const auto& entry = state.at("world").at("quests").at(key);
    if (entry.contains("completedAt")) return;
    const auto& stages = table.at(key);
    if (entry.at("target") != stages.size() || entry.at("progress") != 0)
        throw Error("INVALID_OBJECTIVE_STATE");
    if (current.size() >= max_active) throw Error("TOO_MANY_ACTIVE_OBJECTIVES");
    Json record{{"updatedAt", now}, {"stages", stages}};
    initialize(record, 1);
    state["objectives"][key] = std::move(record);
}

void after(Json& state, const Signals& signals, std::int64_t now) {
    if (signals.empty() || !state.contains("objectives")) return;
    for (auto& record : state.at("objectives")) {
        for (const auto& [id, goal] : goals(record).items()) {
            const auto& signal = goal.at("signal").get_ref<const std::string&>();
            // Several script paths may publish the same fact in one action.
            // Retain its largest server-reported quantity exactly once.
            std::int64_t amount = 0;
            for (const auto& event : signals)
                if (event.type == signal && event.id == goal.at("id"))
                    amount = std::max<std::int64_t>(amount, event.amount);
            if (amount == 0) continue;
            const auto limit = positive(goal.at("target"));
            auto& row = record.at("progress").at(id);
            const auto remaining = limit - number(row.at("submitted"), 0, limit);
            const auto pending = number(row.at("pending"), 0, remaining);
            if (pending == remaining) continue;
            check_clock(record, now);
            row.at("pending") = std::min(remaining, pending + amount);
            record.at("updatedAt") = now;
        }
    }
}

bool apply(Json& state, string_view action, const Json& args, const Json& rules, std::int64_t now, bool /*admin*/) {
    if (action != "objective.submit" && action != "objective.cancel") return false;
    if (now < 0 || now > latest) throw Error("INVALID_TIME");
    if (action == "objective.submit") submit(state, args, rules, now);
    else cancel(state, args, now);
    return true;
}
} // namespace io::xiaohua::domain::objectives
