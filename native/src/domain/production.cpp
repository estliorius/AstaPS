#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace io::xiaohua::domain::production {
namespace {

constexpr std::int64_t daily_points = 300000;
constexpr std::int64_t max_time = 253402300799; // Last second of 9999 UTC.
constexpr std::int64_t max_count = 10000;
constexpr std::size_t max_queues = 4;
const Json default_levels = {1, 5, 10, 15};
const Json empty = Json::object();
const Json initial = {{"lastJobId", 0}, {"updatedAt", 0}, {"points", daily_points}, {"jobs", Json::array()}};

using Keys = std::initializer_list<std::string_view>;

void fields(const Json& object, Keys required, Keys optional = {}) {
    if (!object.is_object() || object.size() > required.size() + optional.size()) throw Error("INVALID_FIELDS");
    for (auto key : required) {
        if (!object.contains(key)) throw Error("MISSING_FIELD");
    }
    for (const auto& [key, value] : object.items()) {
        if (std::find(required.begin(), required.end(), key) == required.end() &&
            std::find(optional.begin(), optional.end(), key) == optional.end()) throw Error("INVALID_FIELDS");
    }
}

const Json& section(const Json& root, std::string_view key) {
    if (!root.contains(key)) return empty;
    const auto& result = root.at(key);
    if (!result.is_object()) throw Error("INVALID_SECTION");
    return result;
}

const Json& levels(const Json& config) {
    return config.contains("queueLevels") ? config.at("queueLevels") : default_levels;
}

// The same bounds apply to live recipes and persisted per-unit snapshots.
// No current stack or slot limit is applied to already purchased inputs.
Json total(const Json& units, std::int64_t count) {
    if (!units.is_object() || units.size() > 128) throw Error("INVALID_ITEMS");
    Json result = Json::object();
    for (const auto& [id, amount] : units.items()) {
        identifier(id);
        const auto quantity = count * positive(amount);
        if (quantity > INT32_MAX) throw Error("STACK_LIMIT");
        result[id] = quantity;
    }
    return result;
}

void check_time(std::int64_t start, std::int64_t seconds, std::int64_t count) {
    if (seconds > (max_time - start) / count) throw Error("INVALID_TIME");
}

void check_capacity(const Json& items, const Json& rules) {
    Json scratch = {{"inventory", Json::object()}};
    economy::grant(scratch, items, rules);
}

void validate_recipe(const Json& recipe, const Json& rules) {
    fields(recipe, {"cost", "items", "seconds", "maxCount"}, {"minLevel", "blueprint", "points"});
    const auto count = number(recipe.at("maxCount"), 1, max_count);
    check_time(0, positive(recipe.at("seconds")), count);
    if (recipe.contains("minLevel")) number(recipe.at("minLevel"), 1, 255);
    const auto points = recipe.contains("points") ? number(recipe.at("points"), 0, daily_points) : 0;
    if (recipe.contains("blueprint")) {
        const auto id = std::to_string(positive(recipe.at("blueprint")));
        if (recipe.at("cost").contains(id)) throw Error("INVALID_BLUEPRINT");
    }
    if ((recipe.at("cost").empty() && !points) || recipe.at("items").empty()) throw Error("INVALID_ITEMS");

    // A single unit must fit in an empty bag. An actual order is checked at
    // start so that no batch can permanently exceed an empty bag's capacity.
    for (auto key : {"cost", "items"}) check_capacity(total(recipe.at(key), 1), rules);
}

void check_queue(const Json& queue, std::int64_t now) {
    fields(queue, {"lastJobId", "updatedAt", "points", "jobs"});
    const auto last = number(queue.at("lastJobId"));
    const auto updated = number(queue.at("updatedAt"), 0, max_time);
    if (now < updated) throw Error("CLOCK_ROLLBACK");
    number(queue.at("points"), 0, daily_points);
    const auto& jobs = queue.at("jobs");
    if (!jobs.is_array() || jobs.size() > max_queues) throw Error("INVALID_FORGE_QUEUE");

    std::int64_t previous = 0;
    for (const auto& job : jobs) {
        fields(job, {"jobId", "id", "startedAt", "count", "seconds", "cost", "items", "points", "pointDay"},
                {"avatarId"});
        if (job.contains("avatarId")) positive(job.at("avatarId"));
        const auto id = positive(job.at("jobId"));
        if (id <= previous || id > last) throw Error("INVALID_FORGE_QUEUE");
        previous = id;
        positive(job.at("id"));
        const auto start = number(job.at("startedAt"), 0, updated);
        const auto count = number(job.at("count"), 1, max_count);
        check_time(start, positive(job.at("seconds")), count);
        number(job.at("pointDay"), 0, economy::period(start, "daily"));
        const auto points = number(job.at("points"), 0, daily_points / count);
        if ((job.at("cost").empty() && !points) || job.at("items").empty()) throw Error("INVALID_FORGE_QUEUE");
        total(job.at("cost"), count);
        total(job.at("items"), count);
    }
}

void start(Json& state, Json& queue, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"id", "count"}, {"avatarId"});
    if (args.contains("avatarId")) {
        const auto key = std::to_string(positive(args.at("avatarId")));
        if (!section(section(state, "world"), "avatars").contains(key)) throw Error("AVATAR_NOT_OWNED");
    }
    const auto id = positive(args.at("id"));
    const auto& config = section(rules, "production");
    const auto& recipes = section(config, "recipes");
    const auto key = std::to_string(id);
    if (!recipes.contains(key)) throw Error("UNKNOWN_FORGE_RECIPE");
    const auto& recipe = recipes.at(key);
    const auto count = number(args.at("count"), 1, number(recipe.at("maxCount"), 1, max_count));
    const auto seconds = positive(recipe.at("seconds"));
    check_time(now, seconds, count);

    const auto level = number(state.at("profile").at("level"), 1, 255);
    if (recipe.contains("minLevel") && level < positive(recipe.at("minLevel"))) throw Error("FORGE_LOCKED");
    if (recipe.contains("blueprint")) {
        const auto& bag = state.at("inventory");
        const auto item = std::to_string(positive(recipe.at("blueprint")));
        if (!bag.contains(item)) throw Error("FORGE_LOCKED");
        positive(bag.at(item));
    }
    auto& jobs = queue.at("jobs");
    const auto& thresholds = levels(config);
    if (jobs.size() >= thresholds.size() || level < positive(thresholds.at(jobs.size()))) {
        throw Error("FORGE_QUEUE_FULL");
    }
    const auto last = number(queue.at("lastJobId"));
    if (last == INT32_MAX) throw Error("FORGE_ID_EXHAUSTED");
    const auto points = recipe.contains("points") ? number(recipe.at("points"), 0, daily_points) : 0;
    const auto remaining = number(queue.at("points")) - count * points;
    if (remaining < 0) throw Error("INSUFFICIENT_FORGE_POINTS");

    const auto cost = total(recipe.at("cost"), count);
    check_capacity(cost, rules);
    check_capacity(total(recipe.at("items"), count), rules);
    jobs.push_back({{"jobId", last + 1}, {"id", id}, {"startedAt", now}, {"count", count},
                    {"seconds", seconds}, {"cost", recipe.at("cost")}, {"items", recipe.at("items")},
                    {"points", points}, {"pointDay", economy::period(now, "daily")}});
    if (args.contains("avatarId")) jobs.back()["avatarId"] = args.at("avatarId");
    queue["lastJobId"] = last + 1;
    queue["points"] = remaining;
    if (!cost.empty() && !economy::apply(state, "inventory.take", {{"items", cost}}, rules, now, true)) {
        throw Error("UNKNOWN_ACTION");
    }
}

std::int64_t completed(const Json& job, std::int64_t now) {
    const auto started = number(job.at("startedAt"), 0, now);
    return std::min(number(job.at("count"), 1, max_count), (now - started) / positive(job.at("seconds")));
}

void settle(Json& state, Json& queue, const Json& args, const Json& rules, std::int64_t now, bool cancel) {
    fields(args, {"jobId"});
    const auto id = positive(args.at("jobId"));
    auto& jobs = queue.at("jobs");
    auto job = std::find_if(jobs.begin(), jobs.end(), [id](const Json& entry) {
        return entry.at("jobId") == id;
    });
    if (job == jobs.end()) throw Error("FORGE_JOB_NOT_FOUND");
    const auto count = number(job->at("count"), 1, max_count);
    const auto started = number(job->at("startedAt"), 0, now);
    const auto seconds = positive(job->at("seconds"));
    const auto ready = completed(*job, now);
    if (cancel) {
        if (ready > 0) throw Error("FORGE_CLAIM_REQUIRED");
        // A previous day's reservation cannot replenish today's budget.
        if (job->at("pointDay") == economy::period(now, "daily")) {
            const auto refund = count * number(job->at("points"));
            queue["points"] = std::min(daily_points, number(queue.at("points")) + refund);
        }
        economy::grant(state, total(job->at("cost"), count), rules);
    } else {
        if (ready == 0) throw Error("FORGE_NOT_READY");
        economy::grant(state, total(job->at("items"), ready), rules);
        if (ready < count) {
            // Advance by whole pieces only, preserving work on the next one.
            (*job)["count"] = count - ready;
            (*job)["startedAt"] = started + ready * seconds;
            return;
        }
    }
    jobs.erase(job);
}

} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& config = section(rules, "production");
    fields(config, {}, {"queueLevels", "recipes"});
    const auto& thresholds = levels(config);
    if (!thresholds.is_array() || thresholds.empty() || thresholds.size() > max_queues) {
        throw Error("INVALID_QUEUE_LEVELS");
    }
    std::int64_t minimum = 1;
    for (const auto& threshold : thresholds) minimum = number(threshold, minimum, 255);
    const auto& recipes = section(config, "recipes");
    if (recipes.size() > 4096) throw Error("TOO_MANY_FORGE_RECIPES");
    for (const auto& [id, recipe] : recipes.items()) {
        identifier(id);
        validate_recipe(recipe, rules);
    }
}

Json catalog(const Json& rules) {
    const auto& config = section(rules, "production");
    return {{"queueLevels", levels(config)}, {"recipes", section(config, "recipes")}};
}

Json orders(const Json& state, std::int64_t now) {
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    const auto& queue = state.contains("production") ? state.at("production") : initial;
    check_queue(queue, now);
    auto jobs = queue.at("jobs");
    for (auto& job : jobs) job["ready"] = completed(job, now);
    return jobs;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/) {
    if (action != "forge.start" && action != "forge.claim" && action != "forge.cancel" &&
        action != "forge.claimAll") return false;
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    const auto& saved = state.contains("production") ? state.at("production") : initial;
    check_queue(saved, now);
    // Publish the queue and point balance only after the inventory transaction succeeds.
    auto queue = saved;
    const auto updated = number(saved.at("updatedAt"), 0, max_time);
    if (economy::period(updated, "daily") != economy::period(now, "daily")) queue["points"] = daily_points;
    queue["updatedAt"] = now;
    if (action == "forge.claimAll") {
        fields(args, {});
        Json bag = {{"inventory", state.at("inventory")}};
        bool any = false;
        for (const auto& job : saved.at("jobs")) {
            if (!completed(job, now)) continue;
            settle(bag, queue, {{"jobId", job.at("jobId")}}, rules, now, false);
            any = true;
        }
        if (!any) throw Error("FORGE_NOT_READY");
        state.at("inventory").swap(bag.at("inventory"));
    } else if (action == "forge.start") {
        start(state, queue, args, rules, now);
    } else {
        settle(state, queue, args, rules, now, action == "forge.cancel");
    }
    state["production"] = std::move(queue);
    return true;
}

} // namespace io::xiaohua::domain::production
