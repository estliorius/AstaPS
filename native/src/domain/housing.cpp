#include <io/xiaohua/domain/housing.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace io::xiaohua::domain::housing {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_types = 128;
constexpr std::size_t max_layout = 128;
constexpr std::size_t max_jobs = 8;
constexpr std::size_t max_blueprints = 8;
constexpr std::size_t max_levels = 32;
constexpr std::int64_t max_units = 9999;
constexpr std::int64_t max_score = 10000;

Json initial(std::int64_t now) {
    return {{"mode", "view"}, {"jobs", Json::object()}, {"furniture", Json::object()},
            {"placements", Json::array()}, {"comfort", 0}, {"bestComfort", 0}, {"income", 0},
            {"coins", 0}, {"lastAt", now}, {"intervalStartedAt", now},
            {"claimed", Json::object()}, {"blueprints", Json::object()}};
}

void check_record(const Json& home, std::int64_t now) {
    fields(home, {"mode", "jobs", "furniture", "placements", "comfort", "bestComfort",
                  "income", "coins", "lastAt", "intervalStartedAt", "claimed", "blueprints"});
    const auto last = number(home.at("lastAt"), 0, last_second);
    if (last > now) throw Error("CLOCK_ROLLBACK");
    number(home.at("intervalStartedAt"), 0, last);
    const auto& mode = home.at("mode");
    if (mode != "view" && mode != "opening" && mode != "edit") throw Error("INVALID_HOME_STATE");
    for (const auto* value : {"comfort", "bestComfort", "income"}) number(home.at(value), 0, max_score * max_layout);
    number(home.at("coins"));
    if (section(home, "jobs").size() > max_jobs || section(home, "furniture").size() > max_types ||
        section(home, "claimed").size() > max_levels || section(home, "blueprints").size() > max_blueprints ||
        !home.at("placements").is_array() || home.at("placements").size() > max_layout)
        throw Error("INVALID_HOME_STATE");
    for (const auto& [id, units] : home.at("furniture").items()) {
        identifier(id);
        number(units, 1, max_units);
    }
    for (const auto& [slot, job] : home.at("jobs").items()) {
        if (identifier(slot) > static_cast<int>(max_jobs)) throw Error("INVALID_HOME_STATE");
        fields(job, {"startedAt", "seconds", "cost", "furnitureId"}, {"avatarId"});
        const auto seconds = number(job.at("seconds"), 1, 604800);
        number(job.at("startedAt"), 0, std::min(last, last_second - seconds));
        positive(job.at("furnitureId"));
        if (job.contains("avatarId")) positive(job.at("avatarId"));
        economy::validate_bundle(job.at("cost"), Json::object());
    }
    for (const auto& [slot, plan] : home.at("blueprints").items()) {
        if (identifier(slot) > static_cast<int>(max_blueprints)) throw Error("INVALID_HOME_STATE");
        fields(plan, {"sceneId", "createdAt", "placements", "comfort"});
        positive(plan.at("sceneId"));
        number(plan.at("createdAt"), 0, last);
        number(plan.at("comfort"), 0, max_score * max_layout);
        if (!plan.at("placements").is_array() || plan.at("placements").size() > max_layout)
            throw Error("INVALID_HOME_STATE");
    }
}

void accrue(Json& home, const Json& config, std::int64_t now) {
    home["lastAt"] = now;
    if (home.at("mode") != "view") return;
    const auto start = number(home.at("intervalStartedAt"), 0, now);
    const auto interval = positive(config.at("intervalSeconds"));
    const auto periods = (now - start) / interval;
    const auto coins = number(home.at("coins"));
    const auto income = number(home.at("income"), 0, max_score * max_layout);
    const auto room = std::max<std::int64_t>(0, positive(config.at("coinLimit")) - coins);
    // Even at the maximum Unix timestamp, periods * income fits in int64.
    home["coins"] = coins + std::min(room, periods * income);
    home["intervalStartedAt"] = start + periods * interval;
}

void start(Json& state, Json& home, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"furnitureId"}, {"avatarId"});
    const auto id = positive(args.at("furnitureId"));
    const auto key = std::to_string(id);
    const auto& types = config.at("furniture");
    if (!types.contains(key)) throw Error("UNKNOWN_FURNITURE");
    const auto& recipe = types.at(key);
    const auto seconds = positive(recipe.at("seconds"));
    if (now > last_second - seconds) throw Error("INVALID_TIME");
    auto& jobs = home.at("jobs");
    const auto stations = positive(config.at("workstations"));
    if (jobs.size() >= static_cast<std::size_t>(stations)) throw Error("HOME_WORKSTATIONS_FULL");
    Json job{{"furnitureId", id}, {"startedAt", now}, {"seconds", seconds}, {"cost", recipe.at("cost")}};
    if (args.contains("avatarId")) {
        const auto avatar = positive(args.at("avatarId"));
        if (!section(section(state, "world"), "avatars").contains(std::to_string(avatar)))
            throw Error("AVATAR_NOT_OWNED");
        for (const auto& other : jobs) {
            if (other.contains("avatarId") && other.at("avatarId") == avatar) throw Error("HOME_AVATAR_BUSY");
        }
        job["avatarId"] = avatar;
    }
    int slot = 1;
    while (jobs.contains(std::to_string(slot))) ++slot;
    jobs[std::to_string(slot)] = std::move(job);
    economy::consume(state, recipe.at("cost"));
}

void finish(Json& state, Json& home, const Json& args, const Json& rules, std::int64_t now, bool cancel) {
    fields(args, {"furnitureId", "slotId"});
    const auto slot = std::to_string(number(args.at("slotId"), 1, max_jobs));
    const auto id = positive(args.at("furnitureId"));
    auto& jobs = home.at("jobs");
    if (!jobs.contains(slot) || jobs.at(slot).at("furnitureId") != id) throw Error("UNKNOWN_FURNITURE_JOB");
    const auto& job = jobs.at(slot);
    const auto ready = number(job.at("startedAt"), 0, last_second) + positive(job.at("seconds"));
    if (cancel) {
        if (now >= ready) throw Error("FURNITURE_COMPLETE");
        economy::grant(state, job.at("cost"), rules);
    } else {
        if (now < ready) throw Error("FURNITURE_NOT_READY");
        auto& inventory = home.at("furniture");
        const auto key = std::to_string(id);
        if (!inventory.contains(key) && inventory.size() >= max_types) throw Error("HOME_INVENTORY_FULL");
        const auto count = inventory.contains(key) ? positive(inventory.at(key)) : 0;
        if (count >= max_units) throw Error("HOME_INVENTORY_FULL");
        inventory[key] = count + 1;
    }
    jobs.erase(slot);
}

void arrange(Json& home, const Json& layout, const Json& config) {
    if (home.at("mode") != "edit") throw Error("HOME_EDIT_REQUIRED");
    if (!layout.is_array() || layout.size() > max_layout) throw Error("INVALID_HOME_LAYOUT");
    const auto side = positive(config.at("gridSize"));
    const auto& types = config.at("furniture");
    const auto& owned = home.at("furniture");
    std::set<std::pair<std::int64_t, std::int64_t>> occupied;
    std::map<std::string, int> used;
    int comfort = 0, income = 0;
    for (const auto& item : layout) {
        fields(item, {"furnitureId", "x", "z", "rotation"});
        const auto id = std::to_string(positive(item.at("furnitureId")));
        if (!types.contains(id)) throw Error("UNKNOWN_FURNITURE");
        const auto x = number(item.at("x"), 0, side - 1);
        const auto z = number(item.at("z"), 0, side - 1);
        if (number(item.at("rotation"), 0, 270) % 90 != 0) throw Error("INVALID_ROTATION");
        if (!occupied.emplace(x, z).second) throw Error("HOME_TILE_OCCUPIED");
        if (!owned.contains(id) || ++used[id] > positive(owned.at(id))) throw Error("FURNITURE_NOT_OWNED");
        comfort += positive(types.at(id).at("comfort"));
        income += static_cast<int>(number(types.at(id).at("coins")));
    }
    home["placements"] = layout;
    home["comfort"] = comfort;
    home["income"] = income;
}

void edit(Json& home, const Json& args, std::int64_t now) {
    fields(args, {"enabled"});
    if (!args.at("enabled").is_boolean()) throw Error("INVALID_EDIT_MODE");
    const auto enable = args.at("enabled").get<bool>();
    if (enable != (home.at("mode") == "view")) throw Error("INVALID_EDIT_MODE");
    if (!enable) home["bestComfort"] = std::max(number(home.at("bestComfort")), number(home.at("comfort")));
    home["mode"] = enable ? "opening" : "view";
    home["intervalStartedAt"] = now;
}

void blueprint(Json& home, const Json& args, const Json& config, std::int64_t now, std::string_view action) {
    fields(args, {"slotId"});
    auto& plans = home.at("blueprints");
    const auto slot = std::to_string(number(args.at("slotId"), 1, max_blueprints));
    if (action == "home.blueprint.save") {
        if (home.at("mode") != "edit") throw Error("HOME_EDIT_REQUIRED");
        if (plans.contains(slot)) throw Error("BLUEPRINT_OCCUPIED");
        plans[slot] = {{"sceneId", config.at("sceneId")}, {"createdAt", now},
                       {"placements", home.at("placements")}, {"comfort", home.at("comfort")}};
    } else {
        if (!plans.contains(slot)) throw Error("UNKNOWN_BLUEPRINT");
        if (action == "home.blueprint.delete") {
            plans.erase(slot);
        } else {
            if (plans.at(slot).at("sceneId") != config.at("sceneId")) throw Error("UNKNOWN_HOME_SCENE");
            arrange(home, plans.at(slot).at("placements"), config);
        }
    }
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("housing")) return;
    const auto& config = section(rules, "housing");
    fields(config, {"sceneId", "gridSize", "workstations", "coinItemId", "coinLimit",
                    "intervalSeconds", "furniture", "levels"});
    positive(config.at("sceneId"));
    number(config.at("gridSize"), 1, 128);
    number(config.at("workstations"), 1, max_jobs);
    number(config.at("intervalSeconds"), 1, 86400);
    const auto coin = std::to_string(positive(config.at("coinItemId")));
    economy::validate_bundle({{coin, config.at("coinLimit")}}, rules);
    const auto& types = section(config, "furniture");
    if (types.empty() || types.size() > max_types) throw Error("INVALID_FURNITURE");
    for (const auto& [key, item] : types.items()) {
        identifier(key);
        fields(item, {"name", "cost", "seconds", "comfort", "coins"});
        text(item.at("name"), 64);
        economy::validate_bundle(item.at("cost"), rules);
        number(item.at("seconds"), 1, 604800);
        number(item.at("comfort"), 1, max_score);
        number(item.at("coins"), 0, max_score);
    }
    const auto& levels = section(config, "levels");
    if (levels.size() > max_levels) throw Error("INVALID_HOME_LEVELS");
    int last = 0;
    for (std::size_t i = 1; i <= levels.size(); ++i) {
        const auto key = std::to_string(i);
        if (!levels.contains(key)) throw Error("INVALID_HOME_LEVELS");
        const auto& level = levels.at(key);
        fields(level, {"comfort", "rewards"});
        const auto score = number(level.at("comfort"), 1, max_score * max_layout);
        if (score <= last) throw Error("INVALID_HOME_LEVELS");
        last = static_cast<int>(score);
        economy::validate_bundle(level.at("rewards"), rules);
    }
}

Json catalog(const Json& rules) {
    return section(rules, "housing");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/) {
    if (!action.starts_with("home.")) return false;
    const auto& config = section(rules, "housing");
    if (config.empty()) throw Error("HOUSING_DISABLED");
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    if (!state.contains("housing") && action != "home.enter") throw Error("HOME_REQUIRED");
    Json home = state.contains("housing") ? section(state, "housing") : initial(now);
    check_record(home, now);
    accrue(home, config, now);
    if (action == "home.enter") {
        fields(args, {});
    } else if (action == "home.make") {
        start(state, home, args, config, now);
    } else if (action == "home.take" || action == "home.cancel") {
        finish(state, home, args, rules, now, action == "home.cancel");
    } else if (action == "home.edit") {
        edit(home, args, now);
    } else if (action == "home.editReady") {
        fields(args, {});
        if (home.at("mode") != "opening") throw Error("INVALID_EDIT_MODE");
        home["mode"] = "edit";
    } else if (action == "home.arrange") {
        fields(args, {"placements"});
        arrange(home, args.at("placements"), config);
    } else if (action == "home.blueprint.save" || action == "home.blueprint.apply" ||
               action == "home.blueprint.delete") {
        blueprint(home, args, config, now, action);
    } else if (action == "home.collect") {
        fields(args, {});
        if (home.at("mode") != "view") throw Error("HOME_EDIT_ACTIVE");
        const auto coins = number(home.at("coins"));
        if (!coins) throw Error("NO_HOME_COINS");
        economy::grant(state, {{std::to_string(positive(config.at("coinItemId"))), coins}}, rules);
        home["coins"] = 0;
    } else if (action == "home.reward") {
        fields(args, {"level"});
        const auto key = std::to_string(positive(args.at("level")));
        const auto& levels = config.at("levels");
        if (!levels.contains(key)) throw Error("UNKNOWN_HOME_LEVEL");
        const auto& level = levels.at(key);
        if (home.at("claimed").contains(key)) throw Error("REWARD_ALREADY_CLAIMED");
        if (number(home.at("bestComfort")) < positive(level.at("comfort"))) throw Error("HOME_LEVEL_REQUIRED");
        economy::grant(state, level.at("rewards"), rules);
        home["claimed"][key] = now;
    } else {
        return false;
    }
    state["housing"] = std::move(home);
    return true;
}
} // namespace io::xiaohua::domain::housing
