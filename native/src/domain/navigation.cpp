#include <io/xiaohua/domain/navigation.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <array>
#include <set>

namespace io::xiaohua::domain::navigation {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::int64_t minutes_per_day = 1440;
constexpr std::int64_t maximum_rate = 3600;
constexpr std::size_t max_corners = 256;
constexpr std::int64_t max_coordinate = 1'000'000;

std::int64_t minute(const Json& value) {
    return number(value, 0, minutes_per_day - 1);
}

bool locked(const Json& state, const Json& config) {
    if (!config.contains("lockedQuests")) return false;
    const auto& quests = section(section(state, "world"), "quests");
    for (const auto& id : config.at("lockedQuests")) {
        auto it = quests.find(std::to_string(positive(id)));
        if (it != quests.end() && !it->contains("completedAt")) return true;
    }
    return false;
}

struct Clock {
    std::int64_t minutes = 0;
    std::int64_t remainder = 0;
    bool paused = false;

    Clock(const Json& state, const Json& config, std::int64_t now) {
        if (now < 0 || now > last_second) throw Error("INVALID_TIME");
        if (!state.contains("navigation")) {
            minutes = minute(config.at("startMinute"));
            return;
        }
        const auto& saved = section(state, "navigation");
        fields(saved, {"day", "minute", "updatedAt", "remainderSeconds", "paused", "isDay"});
        if (!saved.at("paused").is_boolean() || !saved.at("isDay").is_boolean()) throw Error("INVALID_CLOCK");
        const auto last = number(saved.at("updatedAt"), 0, last_second);
        if (last > now) throw Error("CLOCK_ROLLBACK");
        paused = saved.at("paused").get<bool>();
        minutes = number(saved.at("day")) * minutes_per_day + minute(saved.at("minute"));
        remainder = number(saved.at("remainderSeconds"), 0, maximum_rate - 1);
        if (!paused) {
            const auto rate = positive(config.at("secondsPerMinute"));
            const auto elapsed = now - last + remainder;
            minutes += elapsed / rate;
            remainder = elapsed % rate;
        }
    }

    void advance(const Json& args, const Json& config) {
        fields(args, {"minute"}, {"extraDays"});
        if (paused) throw Error("CLOCK_PAUSED");
        const auto target = minute(args.at("minute"));
        const auto days = args.contains("extraDays") ? number(args.at("extraDays"), 0, 7) : 0;
        const auto delta = (target - minutes % minutes_per_day + minutes_per_day) % minutes_per_day
                         + days * minutes_per_day;
        if (delta > number(config.at("maxAdvanceMinutes"))) throw Error("TIME_ADVANCE_LIMIT");
        minutes += delta;
        if (delta) remainder = 0;
    }

    Json snapshot(const Json& config, std::int64_t now) const {
        if (minutes / minutes_per_day > INT32_MAX) throw Error("CLOCK_LIMIT");
        const auto time = minutes % minutes_per_day;
        const bool daytime = time >= config.value("sunrise", 360) && time < config.value("sunset", 1080);
        return {{"day", minutes / minutes_per_day}, {"minute", time}, {"updatedAt", now},
                {"remainderSeconds", remainder}, {"paused", paused}, {"isDay", daytime}};
    }
};

using Point = std::array<std::int64_t, 3>;

Point point(const Json& position) {
    if (!position.is_array() || position.size() != 3) throw Error("INVALID_POSITION");
    Point result{};
    for (std::size_t i = 0; i < 3; ++i) result[i] = number(position.at(i), -max_coordinate, max_coordinate);
    return result;
}

std::int64_t square(std::int64_t value) {
    return value * value;
}

std::int64_t distance_squared(const Point& a, const Point& b) {
    return square(a[0] - b[0]) + square(a[1] - b[1]) + square(a[2] - b[2]);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("navigation")) return;
    const auto& config = section(rules, "navigation");
    fields(config, {"startMinute", "secondsPerMinute", "maxAdvanceMinutes", "allowPause"},
           {"lockedQuests", "sunrise", "sunset"});
    minute(config.at("startMinute"));
    number(config.at("secondsPerMinute"), 1, maximum_rate);
    number(config.at("maxAdvanceMinutes"), 0, 7 * minutes_per_day);
    if (!config.at("allowPause").is_boolean()) throw Error("INVALID_CLOCK");
    if (minute(config.value("sunrise", Json(360))) >= minute(config.value("sunset", Json(1080))))
        throw Error("INVALID_DAYLIGHT");
    if (config.contains("lockedQuests")) {
        const auto& ids = config.at("lockedQuests");
        const auto& quests = section(section(rules, "world"), "quests");
        if (!ids.is_array() || ids.size() > 32) throw Error("INVALID_CLOCK_QUESTS");
        std::set<std::int32_t> seen;
        for (const auto& id : ids) {
            if (!seen.insert(positive(id)).second || !quests.contains(std::to_string(positive(id))))
                throw Error("INVALID_CLOCK_QUESTS");
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "navigation");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/) {
    if (action != "clock.sync" && action != "clock.set" && action != "clock.pause") return false;
    const auto& config = section(rules, "navigation");
    if (config.empty()) throw Error("CLOCK_DISABLED");
    Clock clock(state, config, now);
    if (action == "clock.sync") {
        fields(args, {});
    } else if (action == "clock.set") {
        if (locked(state, config)) throw Error("CLOCK_LOCKED");
        clock.advance(args, config);
    } else {
        fields(args, {"paused"});
        if (!args.at("paused").is_boolean()) throw Error("INVALID_CLOCK");
        clock.paused = args.at("paused").get<bool>();
        // Resuming must remain possible even if an operator disabled pausing.
        if (clock.paused && (!config.at("allowPause").get<bool>() || locked(state, config)))
            throw Error("CLOCK_LOCKED");
    }
    state["navigation"] = clock.snapshot(config, now);
    return true;
}

Json path(const Json& state, const Json& catalog, std::int32_t scene_id, const Json& destination) {
    const auto& record = section(state, "scene");
    if (!record.contains("sceneId") || !record.contains("position") || positive(record.at("sceneId")) != scene_id)
        throw Error("NO_ACTIVE_SCENE");
    const auto& scenes = section(catalog, "scenes");
    const auto key = std::to_string(scene_id);
    if (!scenes.contains(key)) throw Error("UNKNOWN_SCENE");
    const auto& scene = scenes.at(key);
    const auto origin = point(scene.at("spawn"));
    const auto radius = number(scene.at("radius"), 1, max_coordinate);
    const auto step = number(scene.at("maxStep"), 1, radius);
    auto current = point(record.at("position"));
    const auto target = point(destination);
    if (distance_squared(origin, current) > square(radius) || distance_squared(origin, target) > square(radius))
        throw Error("OUTSIDE_SCENE");

    Json route = Json::array();
    // Change inward axes before outward axes. Each intermediate squared radius
    // is at most the larger endpoint radius, including when crossing the origin.
    std::array<std::size_t, 3> axes{0, 1, 2};
    auto change = [&](std::size_t axis) {
        return square(target[axis] - origin[axis]) - square(current[axis] - origin[axis]);
    };
    std::stable_sort(axes.begin(), axes.end(), [&](auto a, auto b) { return change(a) < change(b); });
    for (auto axis : axes) {
        while (current[axis] != target[axis]) {
            if (route.size() >= max_corners) throw Error("PATH_TOO_LONG");
            if (distance_squared(current, target) <= square(step)) {
                route.push_back(target);
                return route;
            }
            current[axis] += std::clamp(target[axis] - current[axis], -step, step);
            route.push_back(current);
        }
    }
    return route;
}
} // namespace io::xiaohua::domain::navigation
