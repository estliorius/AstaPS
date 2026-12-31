#include <io/xiaohua/domain/beacons.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::beacons {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_records = 512;
constexpr std::int64_t max_revision = UINT32_MAX >> 3;

std::string key(const Json& value) { return std::to_string(positive(value)); }
std::int64_t stamp(const Json& value) { return number(value, 0, UINT32_MAX); }

void check_direction(const Json& value) {
    if (value != "north" && value != "east" && value != "south" && value != "west")
        throw Error("BEACON_DIRECTION");
}

void check_pattern(const Json& course) {
    text(course.at("name"), 48);
    const auto window = number(course.at("window"), 2, 5);
    const auto& points = course.at("points");
    if (!points.is_array() || points.size() < 3 || points.size() > 12) throw Error("BEACON_PATTERN");
    number(course.at("passHits"), 1, static_cast<std::int64_t>(points.size()));
    std::set<std::int64_t> gaps;
    std::int64_t prior = 0;
    for (const auto& point : points) {
        fields(point, {"offset", "direction"});
        const auto offset = number(point.at("offset"), 1, 120 - window);
        if (prior) {
            if (offset - prior <= window) throw Error("BEACON_PATTERN");
            gaps.insert(offset - prior);
        }
        prior = offset;
        check_direction(point.at("direction"));
    }
    if (gaps.size() < 2) throw Error("BEACON_PATTERN");
}

const Json& settings(const Json& source) {
    const auto& config = section(source, "beacons");
    if (config.empty()) throw Error("BEACONS_DISABLED");
    return config;
}

const Json& course_for(const Json& data, const Json& config, int id) {
    const bool self = id > private_base;
    const auto& list = self ? section(data, "private") : config.at("courses");
    const auto index = std::to_string(self ? id - private_base : id);
    if (!list.contains(index)) throw Error("BEACON_UNKNOWN");
    return list.at(index);
}

void edit(Json& data, const Json& args, std::int64_t now, bool remove) {
    if (remove) fields(args, {"slot", "version"});
    else fields(args, {"slot", "version", "name", "window", "passHits", "points"});
    const auto slot = number(args.at("slot"), 1, 4);
    const auto id = private_base + slot;
    const auto index = std::to_string(slot);
    const auto version = number(section(data, "versions").value(index, Json(0)), 0, max_revision);
    if (number(args.at("version"), 0, max_revision) != version) throw Error("BEACON_STALE");
    if (version == max_revision) throw Error("HISTORY_FULL");
    if (section(data, "active").value("courseId", Json(0)) == id) throw Error("BEACON_ACTIVE");
    const auto& prior = section(section(data, "private"), index);
    if (remove) {
        if (prior.empty()) throw Error("BEACON_UNKNOWN");
        data.at("private").erase(index);
    } else {
        check_pattern(args);
        if (!prior.empty() && prior.at("name") == args.at("name") && prior.at("window") == args.at("window") &&
            prior.at("passHits") == args.at("passHits") && prior.at("points") == args.at("points"))
            throw Error("BEACON_UNCHANGED");
        Json course = args;
        course.erase("slot");
        course["courseId"] = id;
        course["version"] = version + 1;
        course["savedAt"] = now;
        data["private"][index] = std::move(course);
    }
    // A deleted slot keeps its version to prevent a stale editor or old
    // reference from overwriting a later exercise in the same slot.
    data["versions"][index] = version + 1;
    if (data.contains("records")) data.at("records").erase(std::to_string(id));
}

void start(Json& data, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"courseId", "version", "practice"});
    if (data.contains("active")) throw Error("BEACON_ACTIVE");
    const auto id = positive(args.at("courseId"));
    const auto& course = course_for(data, config, id);
    if (positive(args.at("version")) != course.at("version")) throw Error("BEACON_STALE");
    if (!args.at("practice").is_boolean()) throw Error("INVALID_FIELDS");
    const auto& records = section(data, "records");
    const auto index = std::to_string(id);
    if (!args.at("practice").get<bool>()) {
        if (!records.contains(index) && records.size() >= max_records) throw Error("HISTORY_FULL");
        if (records.contains(index) && positive(records.at(index).at("version")) > positive(course.at("version")))
            throw Error("BEACON_STALE");
    }
    if (course.contains("requiresCourse")) {
        const auto required = key(course.at("requiresCourse"));
        const auto& passed = section(data, "passed");
        if (!passed.contains(required) || stamp(passed.at(required)) > now) throw Error("BEACON_LOCKED");
    }
    if (id < private_base && !args.at("practice").get<bool>()) {
        const auto period = economy::period(now, "daily");
        const auto& day = section(data, "daily");
        if (!day.empty() && number(day.at("period")) > period) throw Error("CLOCK_ROLLBACK");
        const auto count = !day.empty() && day.at("period") == period ? number(day.at("count")) : 0;
        if (count >= positive(config.at("dailyLimit"))) throw Error("BEACON_LIMIT");
        data["daily"] = {{"period", period}, {"count", count + 1}};
    }

    const auto run = number(data.value("lastRunId", Json(0)), 0, INT32_MAX - 1) + 1;
    const auto end = now + positive(course.at("points").back().at("offset")) + positive(course.at("window"));
    if (end > UINT32_MAX) throw Error("INVALID_TIME");
    auto active = course;
    active.update({{"courseId", id}, {"scheduleId", config.at("scheduleId")}, {"runId", run},
                   {"practice", args.at("practice")}, {"startedAt", now}, {"endsAt", end}, {"index", 1},
                   {"sequence", 1}, {"hits", 0}, {"score", 0}, {"streak", 0}, {"bestStreak", 0},
                   {"log", Json::array()}});
    data["lastRunId"] = run;
    data["active"] = std::move(active);
}

Json& session(Json& data, const Json& args) {
    if (!data.contains("active")) throw Error("BEACON_INACTIVE");
    auto& run = data.at("active");
    if (positive(args.at("runId")) != run.at("runId")) throw Error("BEACON_STALE");
    return run;
}

void verify(const Json& data, const Json& active, const Json& config) {
    const auto& current = course_for(data, config, positive(active.at("courseId")));
    if (active.at("scheduleId") != config.at("scheduleId")) throw Error("BEACON_STALE");
    for (auto field : {"version", "name", "window", "passHits", "points", "rewards", "requiresCourse"})
        if (active.value(field, Json(nullptr)) != current.value(field, Json(nullptr))) throw Error("BEACON_STALE");
}

// Expired targets count as misses, even when the player reconnects late.
// Only an input actually accepted in its window advances the input sequence.
void skip_missed(Json& run, std::int64_t now) {
    const auto& points = run.at("points");
    auto index = static_cast<std::size_t>(positive(run.at("index")) - 1);
    while (index < points.size()) {
        const auto& target = points.at(index);
        const auto close = stamp(run.at("startedAt")) + positive(target.at("offset")) + positive(run.at("window"));
        if (now < close) break;
        run["log"].push_back({{"index", index + 1}, {"expected", target.at("direction")}, {"status", "miss"},
                              {"at", close}, {"gain", 0}});
        run["streak"] = 0;
        ++index;
    }
    run["index"] = index + 1;
}

void tap(Json& data, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"runId", "index", "sequence", "direction"});
    auto& run = session(data, args);
    verify(data, run, config);
    check_direction(args.at("direction"));
    const auto sequence = positive(args.at("sequence"));
    if (sequence != run.at("sequence")) throw Error("BEACON_SEQUENCE");
    skip_missed(run, now);
    const auto index = positive(run.at("index"));
    if (static_cast<std::size_t>(index) > run.at("points").size()) throw Error("BEACON_FINISHED");
    if (positive(args.at("index")) != index) throw Error("BEACON_INDEX");
    const auto& target = run.at("points").at(static_cast<std::size_t>(index - 1));
    const auto elapsed = now - stamp(run.at("startedAt")) - positive(target.at("offset"));
    if (elapsed < 0) throw Error("BEACON_EARLY");
    const bool hit = args.at("direction") == target.at("direction");
    const auto gain = hit ? 100 + 10 * (positive(run.at("window")) - 1 - elapsed) : 0;
    const auto streak = hit ? number(run.at("streak")) + 1 : 0;
    run["log"].push_back({{"index", index}, {"sequence", sequence}, {"direction", args.at("direction")},
                           {"expected", target.at("direction")}, {"at", now}, {"status", hit ? "hit" : "wrong"},
                           {"gain", gain}});
    run["index"] = index + 1;
    run["sequence"] = sequence + 1;
    run["streak"] = streak;
    run["bestStreak"] = std::max(streak, number(run.at("bestStreak")));
    run["score"] = number(run.at("score")) + gain;
    if (hit) run["hits"] = number(run.at("hits")) + 1;
}

bool record_result(Json& data, Json& result, std::int64_t now) {
    const auto id = key(result.at("courseId"));
    auto& record = data["records"][id];
    if (record.empty() || record.at("version") != result.at("version")) {
        record = {{"version", result.at("version")}, {"attempts", 0}, {"bestScore", 0}, {"bestHits", 0},
                  {"bestStreak", 0}};
    }
    record["attempts"] = std::min<std::int64_t>(INT32_MAX, number(record.at("attempts")) + 1);
    record["lastAt"] = now;
    result["isNewRecord"] = number(result.at("score")) > number(record.at("bestScore"));
    record["bestScore"] = std::max(number(record.at("bestScore")), number(result.at("score")));
    record["bestHits"] = std::max(number(record.at("bestHits")), number(result.at("hits")));
    record["bestStreak"] = std::max(number(record.at("bestStreak")), number(result.at("bestStreak")));
    if (!result.at("passed").get<bool>() || positive(result.at("courseId")) >= private_base ||
        section(data, "passed").contains(id)) return false;

    data["passed"][id] = now;
    data["pending"][id] = {{"version", result.at("version")}, {"items", result.at("rewards")}};
    return true;
}

void finish(Json& data, const Json& args, const Json& rules, std::int64_t now, bool cancel, Signals& signals) {
    fields(args, {"runId"});
    auto& run = session(data, args);
    if (!cancel) {
        verify(data, run, settings(rules));
        skip_missed(run, now);
        if (static_cast<std::size_t>(positive(run.at("index"))) <= run.at("points").size())
            throw Error("BEACON_RUNNING");
    }
    auto result = std::move(run);
    data.erase("active");
    result["endedAt"] = now;
    result["reason"] = cancel ? "cancelled" : "settled";
    result["passed"] = !cancel && number(result.at("hits")) >= positive(result.at("passHits"));
    result["isNewRecord"] = false;
    const auto id = positive(result.at("courseId"));
    const bool first = !cancel && !result.at("practice").get<bool>() && record_result(data, result, now);
    data["last"] = std::move(result);
    if (first) signals.push_back({"beacons.pass", id});
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "beacons");
    if (config.empty()) return;
    fields(config, {"scheduleId", "dailyLimit", "courses"});
    positive(config.at("scheduleId"));
    number(config.at("dailyLimit"), 1, 32);
    const auto& courses = section(config, "courses");
    if (courses.empty() || courses.size() > 64) throw Error("BEACON_PATTERN");
    for (const auto& [id, course] : courses.items()) {
        if (identifier(id) >= private_base) throw Error("INVALID_ID");
        fields(course, {"version", "name", "window", "passHits", "points", "rewards"}, {"requiresCourse"});
        positive(course.at("version"));
        check_pattern(course);
        economy::validate_bundle(course.at("rewards"), rules);
    }
    for (const auto& [id, item] : courses.items()) {
        auto current = id;
        std::set<std::string> visited;
        while (courses.at(current).contains("requiresCourse")) {
            if (!visited.insert(current).second) throw Error("BEACON_CYCLE");
            current = key(courses.at(current).at("requiresCourse"));
            if (!courses.contains(current)) throw Error("BEACON_UNKNOWN");
        }
    }
}

Json catalog(const Json& rules) { return section(rules, "beacons"); }

Json collection(const Json& state, const Json& source) {
    auto entries = settings(source).at("courses");
    const auto& personal = section(section(state, "beacons"), "private");
    if (personal.size() > 4) throw Error("BEACON_PATTERN");
    for (const auto& [slot, item] : personal.items()) {
        const auto n = identifier(slot);
        if (n > 4 || item.at("courseId") != private_base + n) throw Error("BEACON_PATTERN");
        entries[key(item.at("courseId"))] = item;
    }
    return entries;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "beacons.save" && action != "beacons.delete" && action != "beacons.start" &&
        action != "beacons.tap" && action != "beacons.settle" && action != "beacons.cancel" &&
        action != "beacons.claim") return false;
    if (admin) throw Error("PLAYER_ONLY");
    if (now < 0 || now > UINT32_MAX) throw Error("INVALID_TIME");
    if (stamp(section(state, "beacons").value("lastAt", Json(0))) > now) throw Error("CLOCK_ROLLBACK");
    if ((action == "beacons.start" || action == "beacons.tap") && activity::battle_active(state))
        throw Error("BATTLE_IN_PROGRESS");
    auto next = state;
    auto& data = next["beacons"];
    data["lastAt"] = now;
    if (action == "beacons.cancel" || action == "beacons.settle") {
        finish(data, args, rules, now, action == "beacons.cancel", signals);
    } else if (action == "beacons.claim") {
        // Earned receipts are immutable even after a course retires.
        fields(args, {"courseId"});
        const auto id = key(args.at("courseId"));
        const auto& pending = section(data, "pending");
        if (!pending.contains(id)) throw Error("BEACON_NO_REWARD");
        economy::grant(next, pending.at(id).at("items"), rules);
        data.at("pending").erase(id);
    } else {
        const auto& config = settings(rules);
        if (action == "beacons.start") start(data, args, config, now);
        else if (action == "beacons.tap") tap(data, args, config, now);
        else edit(data, args, now, action == "beacons.delete");
    }
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::beacons
