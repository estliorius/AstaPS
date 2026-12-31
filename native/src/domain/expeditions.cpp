#include <io/xiaohua/domain/expeditions.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>
#include <vector>

namespace io::xiaohua::domain::expeditions {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_jobs = 16;
constexpr std::int32_t max_hours = 168;
constexpr std::int64_t seconds_per_hour = 3600;

void validate_jobs(const Json& jobs, std::int64_t now) {
    if (jobs.size() > max_jobs) throw Error("INVALID_EXPEDITION_STATE");
    std::set<std::int32_t> routes;
    for (const auto& [avatar, job] : jobs.items()) {
        identifier(avatar);
        fields(job, {"routeId", "hours", "startedAt", "finishAt", "items"});
        const auto start = number(job.at("startedAt"), 0, last_second);
        const auto end = number(job.at("finishAt"), 1, last_second);
        const auto hours = number(job.at("hours"), 1, max_hours);
        if (!routes.insert(positive(job.at("routeId"))).second || end - start != hours * seconds_per_hour ||
            !job.at("items").is_object() || job.at("items").empty()) throw Error("INVALID_EXPEDITION_STATE");
        if (now < start) throw Error("CLOCK_ROLLBACK");
    }
}

void start(Json& state, const Json& args, const Json& rules, std::int64_t now, const Json& jobs) {
    fields(args, {"avatarId", "routeId", "hours"});
    const auto avatar = std::to_string(positive(args.at("avatarId")));
    const auto route = positive(args.at("routeId"));
    const auto hours = number(args.at("hours"), 1, max_hours);
    const auto& config = section(rules, "expeditions");
    const auto& routes = section(config, "routes");
    if (!routes.contains(std::to_string(route))) throw Error("UNKNOWN_EXPEDITION");
    if (!section(section(state, "world"), "avatars").contains(avatar)) throw Error("AVATAR_NOT_OWNED");
    if (jobs.contains(avatar)) throw Error("AVATAR_ON_EXPEDITION");
    for (const auto& job : jobs) {
        if (job.at("routeId") == route) throw Error("EXPEDITION_OCCUPIED");
    }
    if (jobs.size() >= static_cast<std::size_t>(positive(config.at("limit")))) throw Error("EXPEDITION_LIMIT");
    const auto& definition = routes.at(std::to_string(route));
    if (positive(state.at("profile").at("level")) < definition.value("minLevel", 1)) throw Error("LEVEL_REQUIRED");
    const auto& options = definition.at("hours");
    if (!options.contains(std::to_string(hours))) throw Error("INVALID_EXPEDITION_DURATION");
    if (now > last_second - hours * seconds_per_hour) throw Error("INVALID_TIME");
    state["expeditions"][avatar] = {{"routeId", route}, {"hours", hours}, {"startedAt", now},
                                     {"finishAt", now + hours * seconds_per_hour},
                                     {"items", options.at(std::to_string(hours))}};
}

void collect(Json& state, const Json& jobs, const std::vector<std::string>& selected, const Json& rules) {
    if (selected.empty()) throw Error("NO_FINISHED_EXPEDITIONS");
    // Each route can yield multiple items. Preflight every grant against the same
    // scratch inventory, then publish the complete bag before removing any job.
    Json scratch = {{"inventory", state.at("inventory")}};
    for (const auto& key : selected) economy::grant(scratch, jobs.at(key).at("items"), rules);
    state["inventory"] = std::move(scratch.at("inventory"));
    for (const auto& key : selected) state.at("expeditions").erase(key);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.contains("expeditions")) return;
    const auto& config = rules.at("expeditions");
    fields(config, {"limit", "routes"});
    number(config.at("limit"), 1, max_jobs);
    const auto& routes = section(config, "routes");
    if (routes.empty() || routes.size() > 512) throw Error("INVALID_EXPEDITION_ROUTES");
    for (const auto& [id, route] : routes.items()) {
        identifier(id);
        fields(route, {"hours"}, {"minLevel"});
        if (route.contains("minLevel")) number(route.at("minLevel"), 1, 255);
        const auto& choices = section(route, "hours");
        if (choices.empty() || choices.size() > 16) throw Error("INVALID_EXPEDITION_DURATION");
        for (const auto& [hours, items] : choices.items()) {
            if (identifier(hours) > max_hours) throw Error("INVALID_EXPEDITION_DURATION");
            if (items.empty()) throw Error("INVALID_ITEMS");
            Json scratch = {{"inventory", Json::object()}};
            economy::grant(scratch, items, rules);
        }
    }
}

Json catalog(const Json& rules) { return section(rules, "expeditions"); }

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    if (action != "expedition.start" && action != "expedition.recall" &&
        action != "expedition.claim" && action != "expedition.claimAll") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& jobs = section(state, "expeditions");
    validate_jobs(jobs, now);
    if (action == "expedition.start") {
        start(state, args, rules, now, jobs);
    } else if (action == "expedition.claimAll") {
        fields(args, {});
        std::vector<std::string> finished;
        for (const auto& [avatar, job] : jobs.items()) {
            if (job.at("finishAt") <= now) finished.push_back(avatar);
        }
        collect(state, jobs, finished, rules);
    } else {
        fields(args, {"avatarId"});
        const auto avatar = std::to_string(positive(args.at("avatarId")));
        if (!jobs.contains(avatar)) throw Error("NO_EXPEDITION");
        const bool finished = jobs.at(avatar).at("finishAt") <= now;
        if (action == "expedition.recall") {
            if (finished) throw Error("EXPEDITION_FINISHED");
            state.at("expeditions").erase(avatar);
        } else {
            if (!finished) throw Error("EXPEDITION_NOT_READY");
            collect(state, jobs, {avatar}, rules);
        }
    }
    return true;
}
} // namespace io::xiaohua::domain::expeditions
