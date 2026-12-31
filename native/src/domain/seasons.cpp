#include <io/xiaohua/domain/seasons.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace io::xiaohua::domain::seasons {
namespace {
using rule_data::fields;
using rule_data::section;

constexpr std::size_t max_seasons = 64;
constexpr std::size_t max_tasks = 128;
constexpr std::size_t max_tiers = 64;
constexpr auto max_time = std::int64_t{UINT32_MAX};

std::int64_t end(const Json& season) { return number(season.at("endsAt"), 1, max_time); }

std::int64_t close(const Json& season) {
    return season.contains("claimUntil") ? number(season.at("claimUntil"), end(season), max_time) : end(season);
}

std::int64_t validate_tasks(const Json& tasks, const SignalSources& sources) {
    if (tasks.empty() || tasks.size() > max_tasks) throw Error("INVALID_SEASON_TASKS");
    std::int64_t daily = 0;
    for (const auto& [key, task] : tasks.items()) {
        identifier(key);
        fields(task, {"signal", "id", "target", "points", "reset"}, {"title"});
        if (task.contains("title")) text(task.at("title"), 128);
        const auto signal = text(task.at("signal"), 32);
        const auto id = positive(task.at("id"));
        if (!sources.contains(signal, id)) throw Error("UNKNOWN_SEASON_SOURCE");
        const auto target = positive(task.at("target"));
        const auto reset = text(task.at("reset"), 8);
        if (reset != "daily" && reset != "weekly" && reset != "never") throw Error("INVALID_REFRESH");
        if ((sources.once(signal, id) && (target != 1 || reset != "never")) ||
            (signal == "daily.claim" && ((reset == "daily" && target > 1) || (reset == "weekly" && target > 7))))
            throw Error("INVALID_SEASON_TARGET");
        const auto points = positive(task.at("points"));
        if (reset == "daily") daily += points;
    }
    if (daily > INT32_MAX) throw Error("SEASON_SCORE_OVERFLOW");
    return daily;
}

void validate_rewards(const Json& season, const Json& rules, std::int64_t daily) {
    const auto& tiers = section(season, "tiers");
    if (tiers.empty() || tiers.size() > max_tiers) throw Error("INVALID_SEASON_TIERS");
    std::map<int, int> thresholds;
    std::set<int> plans;
    for (const auto& [key, tier] : tiers.items()) {
        fields(tier, {"points", "plans"});
        thresholds.emplace(identifier(key), positive(tier.at("points")));
        const auto& options = section(tier, "plans");
        if (!options.contains("1") || options.size() > 8) throw Error("INVALID_SEASON_PLANS");
        std::set<int> ids;
        for (const auto& [id, bundle] : options.items()) {
            ids.insert(identifier(id));
            economy::validate_bundle(bundle, rules);
        }
        if (!plans.empty() && plans != ids) throw Error("INVALID_SEASON_PLANS");
        plans = std::move(ids);
    }
    int previous = 0;
    for (const auto& [id, points] : thresholds) {
        if (points <= previous || points > season.at("scoreLimit")) throw Error("INVALID_SEASON_THRESHOLD");
        previous = points;
    }
    const auto& milestones = section(season, "milestones");
    if (milestones.size() > 16) throw Error("INVALID_MILESTONES");
    std::set<int> scores;
    for (const auto& [key, milestone] : milestones.items()) {
        identifier(key);
        fields(milestone, {"points", "rewards"});
        const auto points = positive(milestone.at("points"));
        if (points > daily || !scores.insert(points).second) throw Error("INVALID_SEASON_THRESHOLD");
        economy::validate_bundle(milestone.at("rewards"), rules);
    }
}

void refresh(Json& record, std::int64_t now) {
    const auto& config = record.at("definition");
    // A claim-only grace period preserves the last earning day and week.
    const auto effective = std::min(now, end(config) - 1);
    const auto day = economy::period(effective, "daily");
    const auto week = economy::period(effective, "weekly");
    if (!record.contains("daily") || record.at("daily").at("period") != day)
        record["daily"] = {{"period", day}, {"score", 0}, {"milestones", Json::object()}};
    if (!record.contains("weekly") || record.at("weekly").at("period") != week)
        record["weekly"] = {{"period", week}, {"score", 0}};
    auto& tasks = record.at("tasks");
    for (const auto& [key, task] : config.at("tasks").items()) {
        const auto period = economy::period(effective, task.at("reset").get_ref<const std::string&>());
        if (!tasks.contains(key) || tasks.at(key).at("period") != period)
            tasks[key] = {{"period", period}, {"progress", 0}};
    }
}

void store(Json& state, const std::string& key, Json record, std::int64_t now) {
    record["lastAt"] = now;
    if (!state.contains("seasons")) state["seasons"] = Json::object();
    auto& history = state.at("seasons");
    if (!history.contains(key) && history.size() >= max_seasons) {
        // Schedules do not overlap. Keep the most recent records instead of
        // growing the save indefinitely as the operator rotates the schedule.
        auto oldest = std::min_element(history.begin(), history.end(), [](const Json& a, const Json& b) {
            return a.at("lastAt") < b.at("lastAt");
        });
        history.erase(oldest);
    }
    history[key] = std::move(record);
}

void claim_task(Json& record, const std::string& key, std::int64_t now) {
    const auto& config = record.at("definition");
    const auto& tasks = config.at("tasks");
    if (!tasks.contains(key)) throw Error("UNKNOWN_SEASON_TASK");
    const auto& task = tasks.at(key);
    auto& status = record.at("tasks").at(key);
    if (status.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    if (status.at("progress") != task.at("target")) throw Error("REWARD_NOT_READY");

    const auto points = number(task.at("points"), 1);
    auto& weekly = record.at("weekly").at("score");
    const auto earned = number(weekly, 0, positive(config.at("weeklyCap")));
    const auto total = number(record.at("score"), 0, positive(config.at("scoreLimit")));
    const auto credit = std::min({points, positive(config.at("weeklyCap")) - earned,
                                   positive(config.at("scoreLimit")) - total});
    weekly = earned + credit;
    record["score"] = total + credit;
    // Daily milestones are independent of the season and weekly score caps.
    if (task.at("reset") == "daily") {
        auto& daily = record.at("daily").at("score");
        daily = number(daily, 0, INT32_MAX - points) + points;
    }
    status["credited"] = credit;
    status["claimedAt"] = now;
}

void take_tier(Json& state, Json& record, const Json& args, const Json& rules, std::int64_t now) {
    const auto key = std::to_string(positive(args.at("tierId")));
    const auto& tiers = record.at("definition").at("tiers");
    if (!tiers.contains(key)) throw Error("UNKNOWN_SEASON_TIER");
    if (record.at("tiers").contains(key)) throw Error("REWARD_ALREADY_CLAIMED");
    const auto& tier = tiers.at(key);
    if (record.at("score") < tier.at("points")) throw Error("REWARD_NOT_READY");
    const auto plan = positive(record.at("planId"));
    if (args.contains("planId") && positive(args.at("planId")) != plan) throw Error("SEASON_PLAN_MISMATCH");
    economy::grant(state, tier.at("plans").at(std::to_string(plan)), rules);
    record.at("tiers")[key] = {{"claimedAt", now}, {"planId", plan}};
}

void take_milestones(Json& state, Json& record, const Json& rules, std::int64_t now) {
    auto& daily = record.at("daily");
    auto& taken = daily.at("milestones");
    Json bag{{"inventory", state.at("inventory")}};
    bool any = false;
    for (const auto& [key, milestone] : section(record.at("definition"), "milestones").items()) {
        if (taken.contains(key) || daily.at("score") < milestone.at("points")) continue;
        economy::grant(bag, milestone.at("rewards"), rules);
        taken[key] = now;
        any = true;
    }
    if (!any) throw Error("REWARD_NOT_READY");
    state.at("inventory").swap(bag.at("inventory"));
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& schedule = section(rules, "seasons");
    if (schedule.empty()) return;
    if (schedule.size() > max_seasons) throw Error("TOO_MANY_SEASONS");
    const SignalSources sources(rules);
    std::map<std::int64_t, std::int64_t> windows;
    for (const auto& [key, season] : schedule.items()) {
        identifier(key);
        fields(season, {"title", "startsAt", "endsAt", "weeklyCap", "scoreLimit", "tasks", "tiers"},
               {"claimUntil", "milestones"});
        text(season.at("title"), 128);
        const auto start = number(season.at("startsAt"), 0, max_time);
        if (start >= end(season)) throw Error("INVALID_SEASON_WINDOW");
        if (!windows.emplace(start, close(season)).second) throw Error("OVERLAPPING_SEASONS");
        number(season.at("weeklyCap"), 1, positive(season.at("scoreLimit")));
        validate_rewards(season, rules, validate_tasks(section(season, "tasks"), sources));
        if (season.dump().size() > 48 * 1024) throw Error("SEASON_TOO_LARGE");
    }
    std::int64_t last = 0;
    for (const auto& [start, until] : windows) {
        if (start < last) throw Error("OVERLAPPING_SEASONS");
        last = until;
    }
}

Json catalog(const Json& rules) { return section(rules, "seasons"); }

std::int32_t current(const Json& schedule, std::int64_t now) {
    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    for (const auto& [key, season] : schedule.items()) {
        if (now >= season.at("startsAt") && now < close(season)) return identifier(key);
    }
    return 0;
}

Json snapshot(const Json& state, const Json& schedule, std::int32_t id, std::int64_t now) {
    const auto key = std::to_string(id);
    if (!schedule.contains(key)) throw Error("UNKNOWN_SEASON");
    if (current(schedule, now) != id) throw Error("SEASON_CLOSED");
    const auto& history = section(state, "seasons");
    for (const auto& prior : history) {
        if (prior.at("lastAt") > now) throw Error("CLOCK_ROLLBACK");
    }
    Json record;
    if (!history.contains(key)) {
        record = {{"definition", schedule.at(key)}, {"tasks", Json::object()}, {"tiers", Json::object()},
                  {"score", 0}, {"planId", 1}};
    } else {
        record = history.at(key);
        const auto& saved = record.at("definition");
        if (saved.at("startsAt") != schedule.at(key).at("startsAt") || now >= close(saved))
            throw Error("SEASON_CLOSED");
    }
    refresh(record, now);
    return record;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action == "season.task") fields(args, {"seasonId", "taskId"});
    else if (action == "season.tier") fields(args, {"seasonId", "tierId"}, {"planId"});
    else if (action == "season.plan") fields(args, {"seasonId", "planId"}, {"noRemind"});
    else if (action == "season.view" || action == "season.milestones") fields(args, {"seasonId"});
    else return false;

    const auto id = positive(args.at("seasonId"));
    auto record = snapshot(state, section(rules, "seasons"), id, now);
    if (action == "season.task") {
        claim_task(record, std::to_string(positive(args.at("taskId"))), now);
    } else if (action == "season.tier") {
        take_tier(state, record, args, rules, now);
    } else if (action == "season.plan") {
        const auto plan = positive(args.at("planId"));
        if (!record.at("definition").at("tiers").front().at("plans").contains(std::to_string(plan)))
            throw Error("UNKNOWN_SEASON_PLAN");
        if (args.contains("noRemind") && !args.at("noRemind").is_boolean()) throw Error("INVALID_FIELDS");
        record["planId"] = plan;
        record["noRemind"] = args.value("noRemind", false);
    } else if (action == "season.view") {
        if (!record.contains("viewedAt")) record["viewedAt"] = now;
    } else {
        take_milestones(state, record, rules, now);
    }
    store(state, std::to_string(id), std::move(record), now);
    return true;
}

void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now) {
    if (signals.empty()) return;
    const auto& schedule = section(rules, "seasons");
    const auto id = current(schedule, now);
    if (!id) return;
    const auto key = std::to_string(id);
    const auto& live = schedule.at(key);
    const auto& history = section(state, "seasons");
    const auto& config = history.contains(key) ? history.at(key).at("definition") : live;
    if (config.at("startsAt") != live.at("startsAt") || now >= end(live) || now >= end(config)) return;
    // Avoid creating or copying a season snapshot for unrelated actions.
    Json next;
    for (const auto& [task_id, task] : config.at("tasks").items()) {
        for (const auto& signal : signals) {
            if (task.at("id") != signal.id || task.at("signal").get_ref<const std::string&>() != signal.type) continue;
            if (signal.amount < 1) throw Error("INVALID_SEASON_SIGNAL");
            if (next.is_null()) next = snapshot(state, schedule, id, now);
            auto& status = next.at("tasks").at(task_id);
            const auto target = number(task.at("target"), 1);
            if (status.contains("claimedAt")) break;
            auto& progress = status.at("progress");
            progress = std::min(target, number(progress, 0, target) + signal.amount);
        }
    }
    if (!next.is_null()) store(state, key, std::move(next), now);
}
} // namespace io::xiaohua::domain::seasons
