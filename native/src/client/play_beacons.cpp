#include "play_commands.hpp"

namespace io::xiaohua::client::detail::commands {
namespace {
constexpr std::int32_t private_base = 900000;
constexpr std::int32_t slot_version = UINT32_MAX >> 3;

bool direction(const std::string& text) {
    return text == "north" || text == "south" || text == "west" || text == "east";
}

std::int64_t count(const Json& n, std::int64_t lower = 1, std::int64_t upper = INT32_MAX) {
    require(n.is_number_unsigned() && n >= lower && n <= upper, "INVALID_BEACONS");
    return n.get<std::int64_t>();
}

int beacon_key(const std::string& key, int upper) {
    int id{};
    const auto end = key.data() + key.size();
    const auto [pos, ec] = std::from_chars(key.data(), end, id);
    require(ec == std::errc{} && pos == end && id > 0 && id <= upper && key == std::to_string(id), "INVALID_BEACONS");
    return id;
}

Json course(const Json& source) {
    const auto window = count(source.at("window"), 2, 5);
    const auto& points = source.at("points");
    require(points.is_array() && points.size() >= 3 && points.size() <= 12);
    Json out{{"points", Json::array()}, {"version", count(source.at("version"))}, {"window", window},
             {"passHits", count(source.at("passHits"), 1, static_cast<int>(points.size()))}};
    auto prior = std::int64_t{0};
    std::set<std::int64_t> gaps;
    for (const auto& target : points) {
        const auto offset = count(target.at("offset"), 1, 120 - window);
        const auto& heading = target.at("direction");
        require(heading.is_string() && direction(heading.get_ref<const std::string&>()));
        if (prior) {
            require(offset > prior + window);
            gaps.insert(offset - prior);
        }
        out["points"].push_back({{"offset", offset}, {"direction", heading}});
        prior = offset;
    }
    require(gaps.size() >= 2);
    if (source.contains("requiresCourse")) out["requiresCourse"] = count(source.at("requiresCourse"), 1, private_base - 1);
    return out;
}

Json run_summary(const Json& src, bool finished) {
    auto out = course(src);
    const auto size = static_cast<int>(out.at("points").size());
    const auto start = count(src.at("startedAt"), 0, UINT32_MAX);
    const auto end = count(src.at("endsAt"), 1, UINT32_MAX);
    require(end == start + count(src.at("points").back().at("offset")) + count(src.at("window")));
    const auto index = count(src.at("index"), 1, size + 1);
    const auto seq = count(src.at("sequence"), 1, index);
    const auto hits = count(src.at("hits"), 0, seq - 1);
    const auto best = count(src.at("bestStreak"), 0, hits);
    const auto score = count(src.at("score"), hits * 100, hits * 140);
    require(src.at("practice").is_boolean());
    out.update({{"runId", count(src.at("runId"))}, {"courseId", count(src.at("courseId"), 1, private_base + 4)},
                {"practice", src.at("practice")}, {"startedAt", start}, {"endsAt", end}, {"index", index},
                {"sequence", seq}, {"hits", hits}, {"score", score}, {"bestStreak", best},
                {"streak", count(src.at("streak"), 0, best)}});
    if (finished) {
        const auto& reason = src.at("reason");
        require(reason == "cancelled" || (reason == "settled" && index == size + 1));
        const bool passed = reason == "settled" && hits >= count(src.at("passHits"));
        require(src.at("passed") == passed && src.at("isNewRecord").is_boolean());
        out.update({{"reason", reason}, {"passed", passed}, {"isNewRecord", src.at("isNewRecord")}});
    }
    return out;
}

Json saved(const Json& source) {
    Json out{{"private", Json::object()}, {"versions", Json::object()}, {"pending", Json::array()}};
    if (source.contains("versions")) {
        const auto& versions = source.at("versions");
        require(versions.is_object() && versions.size() <= 4);
        for (const auto& [slot, n] : versions.items()) {
            beacon_key(slot, 4);
            out["versions"][slot] = count(n, 1, slot_version);
        }
    }
    if (source.contains("private")) {
        const auto& slots = source.at("private");
        require(slots.is_object() && slots.size() <= 4);
        for (const auto& [slot, value] : slots.items()) {
            const auto id = private_base + beacon_key(slot, 4);
            require(count(value.at("courseId")) == id && out.at("versions").at(slot) == value.at("version"));
            auto entry = course(value);
            entry["courseId"] = id;
            out["private"][slot] = std::move(entry);
        }
    }
    if (source.contains("pending")) {
        const auto& pending = source.at("pending");
        require(pending.is_object() && pending.size() <= 512);
        for (const auto& [key, value] : pending.items()) {
            count(value.at("version"));
            out["pending"].push_back(beacon_key(key, private_base - 1));
        }
    }
    if (source.contains("active")) out["active"] = run_summary(source.at("active"), false);
    if (source.contains("last")) out["last"] = run_summary(source.at("last"), true);
    return out;
}
} // namespace

Command beacons(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto id = [&] {
        const auto number = integer(words[1], 1, private_base + 4);
        if (number == private_base) invalid();
        return number;
    };
    if (n == 1 && name == "beacons.list") return {name, "catalog", Json::object(), false, false};
    if (n == 1 && name == "beacons.status") return {name, "player", Json::object(), false, false};
    if (n == 4 && name == "beacons.start" && (words[3] == "practice" || words[3] == "ranked"))
        return {name, "beacons.start", {{"courseId", id()}, {"version", integer(words[2])}, {"practice", words[3] == "practice"}}};
    if (n == 5 && name == "beacons.tap" && direction(words[4]))
        return {name, "beacons.tap", {{"runId", integer(words[1])}, {"index", integer(words[2], 1, 12)},
                                       {"sequence", integer(words[3], 1, 12)}, {"direction", words[4]}}};
    if (n == 2 && (name == "beacons.settle" || name == "beacons.cancel"))
        return {name, name == "beacons.settle" ? "beacons.settle" : "beacons.cancel", {{"runId", integer(words[1])}}};
    if (n == 2 && name == "beacons.claim")
        return {name, "beacons.claim", {{"courseId", integer(words[1], 1, private_base - 1)}}};
    if (n == 3 && name == "beacons.delete")
        return {name, "beacons.delete", {{"slot", integer(words[1], 1, 4)}, {"version", integer(words[2], 1, slot_version)}}};
    if (n >= 11 && n <= 29 && n % 2 == 1 && name == "beacons.save") {
        const auto slot = integer(words[1], 1, 4);
        const auto window = integer(words[3], 2, 5);
        Json targets = Json::array();
        std::set<std::int32_t> gaps;
        std::int32_t prior = 0;
        for (std::size_t i = 5; i < n; i += 2) {
            const auto offset = integer(words[i], 1, 120 - window);
            if (!direction(words[i + 1]) || (prior && offset <= prior + window)) invalid();
            if (prior) gaps.insert(offset - prior);
            prior = offset;
            targets.push_back({{"offset", offset}, {"direction", words[i + 1]}});
        }
        if (gaps.size() < 2) invalid();
        return {name, "beacons.save", {{"slot", slot}, {"version", integer(words[2], 0, slot_version)},
                                        {"name", "Practice " + std::to_string(slot)}, {"window", window},
                                        {"passHits", integer(words[4], 1, static_cast<int>(targets.size()))},
                                        {"points", targets}}};
    }
    invalid();
}

Json beacons_result(const Command& cmd, const Json& state) {
    const auto& args = cmd.args;
    if (cmd.name == "beacons.status" && !state.contains("beacons")) return saved(Json::object());
    const auto& data = state.at("beacons");
    auto out = saved(data);
    if (cmd.name == "beacons.start") {
        const auto& active = out.at("active");
        for (const auto* key : {"courseId", "version", "practice"}) require(active.at(key) == args.at(key));
        require(active.at("index") == 1 && active.at("sequence") == 1);
    } else if (cmd.name == "beacons.tap") {
        const auto& active = out.at("active");
        require(active.at("runId") == args.at("runId") && active.at("index") == args.at("index").get<int>() + 1 &&
                active.at("sequence") == args.at("sequence").get<int>() + 1);
    } else if (cmd.name == "beacons.cancel" || cmd.name == "beacons.settle") {
        const auto& last = out.at("last");
        require(!out.contains("active") && last.at("runId") == args.at("runId") &&
                last.at("reason") == (cmd.name == "beacons.cancel" ? "cancelled" : "settled"));
    } else if (cmd.name == "beacons.claim") {
        const auto& ids = out.at("pending");
        require(std::find(ids.begin(), ids.end(), args.at("courseId")) == ids.end());
        out["claimed"] = args.at("courseId");
    } else if (cmd.name == "beacons.save" || cmd.name == "beacons.delete") {
        const auto key = std::to_string(args.at("slot").get<int>());
        require(out.at("versions").at(key) == args.at("version").get<int>() + 1);
        if (cmd.name == "beacons.delete") require(!out.at("private").contains(key));
        else for (const auto* field : {"window", "passHits", "points"})
            require(out.at("private").at(key).at(field) == args.at(field));
    }
    return out;
}

Json beacons_list(const Json& catalog) {
    if (!catalog.contains("beacons") || catalog.at("beacons").empty()) throw Rejected{"BEACONS_DISABLED"};
    const auto& config = catalog.at("beacons");
    const auto& courses = config.at("courses");
    require(courses.is_object() && !courses.empty() && courses.size() <= 64);
    Json out{{"dailyLimit", count(config.at("dailyLimit"), 1, 32)}, {"courses", Json::object()}};
    for (const auto& [key, row] : courses.items()) {
        beacon_key(key, private_base - 1);
        out["courses"][key] = course(row);
    }
    return out;
}
} // namespace io::xiaohua::client::detail::commands
