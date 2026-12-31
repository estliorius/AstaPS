#include <io/xiaohua/domain/compounds.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include "quantities.hpp"

#include <algorithm>
#include <utility>

namespace io::xiaohua::domain::compounds {
namespace {
using rule_data::fields;
using rule_data::section;
using quantities::total;

constexpr std::int64_t max_time = 253402300799;
constexpr std::int64_t max_count = 10000;
constexpr std::size_t max_queues = 128;

const Json& recipes(const Json& rules) {
    return section(section(rules, "production"), "compounds");
}

const Json& queues(const Json& state, std::int64_t now) {
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    const auto& stored = section(state, "compounds");
    if (stored.size() > max_queues) throw Error("INVALID_COMPOUND_QUEUE");
    return stored;
}

struct Status {
    std::int64_t start, seconds, count, ready;
    std::int64_t next() const {
        return ready == count ? 0 : start + (ready + 1) * seconds;
    }
};

// Read projections and settlements both use the same per-unit price and clock.
// Never recompute outstanding outputs from a replacement recipe.
Status inspect(const Json& order, std::int64_t now) {
    fields(order, {"startedAt", "updatedAt", "count", "seconds", "cost", "items", "groupId"});
    const auto start = number(order.at("startedAt"), 0, max_time);
    if (number(order.at("updatedAt"), 0, max_time) > now || start > now) throw Error("CLOCK_ROLLBACK");
    const auto count = number(order.at("count"), 1, max_count);
    const auto seconds = number(order.at("seconds"), 1);
    if (seconds > (max_time - start) / count) throw Error("INVALID_TIME");
    number(order.at("groupId"));
    if (order.at("cost").empty() || order.at("items").empty()) throw Error("INVALID_COMPOUND_QUEUE");
    total(order.at("cost"), count);
    total(order.at("items"), count);
    return {start, seconds, count, std::min(count, (now - start) / seconds)};
}

void start(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"id", "count"});
    const auto key = std::to_string(positive(args.at("id")));
    const auto added = number(args.at("count"), 1, max_count);
    const auto& table = recipes(rules);
    if (!table.contains(key)) throw Error("UNKNOWN_COMPOUND");
    const auto& recipe = table.at(key);
    if (!eligible(state, recipe)) throw Error("COMPOUND_LOCKED");
    const auto& active = queues(state, now);
    const auto seconds = positive(recipe.at("seconds"));
    const auto group = recipe.value("groupId", 0);
    auto start = now;
    auto count = added;
    if (active.contains(key)) {
        const auto& existing = active.at(key);
        const auto current = inspect(existing, now);
        if (current.seconds != seconds || existing.at("items") != recipe.at("items") ||
            existing.at("cost") != recipe.at("cost") || existing.at("groupId") != group)
            throw Error("COMPOUND_RECIPE_CHANGED");
        count += current.count;
        // Keep old finished products collectable, but never spend idle time on new units.
        start = current.ready == current.count ? now - current.ready * seconds : current.start;
    } else if (active.size() >= max_queues) {
        throw Error("COMPOUND_LIMIT");
    }
    if (count > positive(recipe.at("maxCount"))) throw Error("COMPOUND_QUEUE_FULL");
    if (seconds > (max_time - start) / count) throw Error("INVALID_TIME");
    const auto cost = total(recipe.at("cost"), added);
    economy::validate_bundle(total(recipe.at("items"), count), rules);
    Json order{{"startedAt", start}, {"updatedAt", now}, {"count", count}, {"seconds", seconds},
               {"groupId", group}, {"cost", recipe.at("cost")}, {"items", recipe.at("items")}};
    economy::consume(state, cost);
    state["compounds"][key] = std::move(order);
}

struct Settlement {
    Json items = Json::object();
    Json remaining = Json::object();
};

Settlement plan(const Json& state, const Json& args, std::int64_t now) {
    fields(args, {}, {"id", "groupId", "all"});
    if (args.size() != 1 || (args.contains("all") && args.at("all") != true)) throw Error("INVALID_COMPOUND_TARGET");
    const auto id = args.contains("id") ? positive(args.at("id")) : 0;
    const auto group = args.contains("groupId") ? positive(args.at("groupId")) : 0;
    Settlement result;
    for (const auto& [key, job] : queues(state, now).items()) {
        const auto recipe = identifier(key);
        if ((id && recipe != id) || (group && job.at("groupId") != group)) {
            result.remaining[key] = job;
            continue;
        }
        const auto status = inspect(job, now);
        if (status.ready > 0) {
            const auto earned = total(job.at("items"), status.ready);
            for (const auto& [item, quantity] : earned.items()) {
                const auto count = result.items.value(item, std::int64_t{0}) + positive(quantity);
                if (count > INT32_MAX) throw Error("STACK_LIMIT");
                result.items[item] = count;
            }
            if (result.items.size() > 128) throw Error("COMPOUND_REWARD_LIMIT");
        }
        if (status.ready == status.count) continue;
        auto& saved = result.remaining[key] = job;
        if (status.ready) {
            saved.at("count") = status.count - status.ready;
            // Keep progress towards the next unit when claiming midway through a queue.
            saved.at("startedAt") = status.start + status.seconds * status.ready;
            saved.at("updatedAt") = now;
        }
    }
    if (result.items.empty()) throw Error("COMPOUND_NOT_READY");
    return result;
}
} // namespace

void validate(const Json& rules) {
    const auto& table = recipes(rules);
    if (table.size() > 4096) throw Error("TOO_MANY_COMPOUNDS");
    for (const auto& [key, recipe] : table.items()) {
        identifier(key);
        fields(recipe, {"cost", "items", "seconds", "maxCount"}, {"groupId", "minLevel"});
        positive(recipe.at("seconds"));
        number(recipe.at("maxCount"), 1, max_count);
        if (recipe.contains("groupId")) positive(recipe.at("groupId"));
        if (recipe.contains("minLevel")) number(recipe.at("minLevel"), 1, 255);
        economy::validate_bundle(recipe.at("cost"), rules);
        economy::validate_bundle(recipe.at("items"), rules);
    }
}

bool eligible(const Json& state, const Json& recipe) {
    return positive(state.at("profile").at("level")) >= recipe.value("minLevel", 1);
}

Json orders(const Json& state, std::int64_t now) {
    auto result = Json::array();
    for (const auto& [key, job] : queues(state, now).items()) {
        auto status = inspect(job, now);
        result.push_back({{"id", identifier(key)}, {"outputCount", status.ready},
                          {"waitCount", status.count - status.ready}, {"outputTime", status.next()}});
    }
    return result;
}

Json rewards(const Json& state, const Json& args, std::int64_t now) {
    return plan(state, args, now).items;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    if (action == "compound.start") {
        start(state, args, rules, now);
    } else if (action == "compound.claim") {
        auto settlement = plan(state, args, now);
        economy::grant(state, settlement.items, rules);
        state.at("compounds").swap(settlement.remaining);
    } else {
        return false;
    }
    return true;
}
} // namespace io::xiaohua::domain::compounds
