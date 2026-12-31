#include <io/xiaohua/domain/draws.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include "quantities.hpp"

#include <openssl/rand.h>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::draws {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_albums = 128;
constexpr std::size_t max_history = 50;
constexpr int max_count = 10;

std::int64_t stamp(const Json& value) { return number(value, 0, UINT32_MAX); }

bool active(const Json& spec, std::int64_t now) {
    return stamp(spec.at("startsAt")) <= now && now < stamp(spec.at("endsAt"));
}

const Json& config_for(const Json& record, const Json& source, std::int64_t now) {
    const auto& config = section(source, "draws");
    if (config.empty()) throw Error("DRAWS_DISABLED");
    if (now < 0 || now > UINT32_MAX) throw Error("INVALID_TIME");
    if (stamp(record.value("lastAt", Json(0))) > now) throw Error("CLOCK_ROLLBACK");
    return config;
}

Json today(const Json& record, std::int64_t now) {
    const auto period = economy::period(now, "daily");
    const auto& daily = section(record, "daily");
    if (!daily.empty()) {
        const auto saved = number(daily.at("period"));
        if (saved > period) throw Error("CLOCK_ROLLBACK");
        if (saved == period) return daily;
    }
    return {{"period", period}, {"count", 0}, {"bySchedule", Json::object()}};
}

std::int64_t used(const Json& daily, const std::string& id) {
    return number(daily.at("bySchedule").value(id, Json(0)));
}

std::int64_t remaining(const Json& daily, const Json& config, const std::string& id) {
    const auto global = positive(config.at("dailyLimit")) - number(daily.at("count"));
    const auto local = positive(config.at("schedules").at(id).at("dailyLimit")) - used(daily, id);
    return std::max<std::int64_t>(0, std::min(global, local));
}

// Reserve the largest possible output for every material before requesting
// entropy. A full bag must never selectively reject an unwanted outcome.
Json reserve(const Json& spec) {
    auto bound = spec.at("discover");
    for (const auto& [id, value] : spec.at("duplicate").items())
        bound[id] = std::max(number(bound.value(id, Json(0))), number(value));
    return bound;
}

// Reject the incomplete tail of the 32-bit range before taking the remainder.
// The public sequence is only an optimistic concurrency check.
std::int32_t choose(const Json& cards) {
    std::uint64_t total = 0;
    for (const auto& card : cards) total += positive(card.at("weight"));
    constexpr std::uint64_t span = std::uint64_t{1} << 32;
    const auto limit = span - span % total;
    for (int attempt = 0; attempt < 64; ++attempt) {
        std::uint32_t random{};
        if (RAND_bytes(reinterpret_cast<unsigned char*>(&random), sizeof random) != 1)
            throw Error("DRAW_UNAVAILABLE");
        if (random >= limit) continue;
        auto ticket = random % total;
        for (const auto& [id, card] : cards.items()) {
            const auto weight = static_cast<std::uint64_t>(positive(card.at("weight")));
            if (ticket < weight) return identifier(id);
            ticket -= weight;
        }
    }
    throw Error("DRAW_UNAVAILABLE");
}

void select(Json& album, const Json& spec, const Json& args) {
    if (!album.at("opened").get<bool>()) throw Error("DRAW_WISH_CLOSED");
    const auto item = number(args.at("itemId"));
    if (item && !spec.at("cards").contains(std::to_string(item))) throw Error("UNKNOWN_CARD");
    if (album.at("wishId") == item) throw Error("DRAW_WISH_UNCHANGED");
    album["wishId"] = item;
    album["progress"] = 0;
}

void take(Json& next, const Json& spec, Json& album, const Json& rules,
          int slot, int schedule, int sequence, std::int64_t now) {
    const auto wish = number(album.at("wishId"));
    const auto progress = number(album.at("progress"));
    const bool guaranteed = wish && progress + 1 >= positive(spec.at("guarantee"));
    const auto item = guaranteed ? wish : choose(spec.at("cards"));
    const auto id = std::to_string(item);
    auto& owned = album.at("owned");
    const auto prior = number(owned.value(id, Json(0)));
    const auto& items = spec.at(prior ? "duplicate" : "discover");
    auto new_materials = Json::array();
    for (const auto& [key, amount] : items.items())
        if (!next.at("inventory").contains(key)) new_materials.push_back(identifier(key));
    economy::grant(next, items, rules);
    album["progress"] = wish && item != wish ? progress + 1 : 0;
    owned[id] = prior + 1;
    auto& log = next.at("draws").at("history");
    if (log.size() >= max_history) log.erase(log.begin());
    log.push_back({{"sequence", sequence}, {"slot", slot}, {"scheduleId", schedule}, {"itemId", item},
                   {"name", spec.at("cards").at(id).at("name")}, {"isNew", prior == 0},
                   {"guaranteed", guaranteed}, {"items", items}, {"newMaterials", new_materials}, {"at", now}});
}

void pull(Json& next, const Json& args, const Json& rules, const Json& config,
          const std::string& id, int sequence, std::int64_t now) {
    auto& record = next.at("draws");
    auto& daily = record.at("daily");
    auto& album = record.at("albums").at(id);
    const auto& spec = config.at("schedules").at(id);
    if (positive(args.at("sequence")) != sequence) throw Error("DRAW_STALE");
    const auto count = number(args.at("count"), 1, max_count);
    if (count > remaining(daily, config, id)) throw Error("LIMIT_REACHED");
    const auto total = number(album.at("total")) + count;
    if (total > INT32_MAX) throw Error("HISTORY_FULL");
    album["total"] = total;
    daily["count"] = number(daily.at("count")) + count;
    daily["bySchedule"][id] = used(daily, id) + count;
    auto probe = Json{{"inventory", next.at("inventory")}};
    economy::grant(probe, quantities::total(reserve(spec), count), rules);
    // The storage layer limits player records to 16 MiB. Reserve ample space
    // for ten bounded ledger entries and inventory keys before any selection.
    if (next.dump().size() > 16U * 1024 * 1024 - 32768U) throw Error("HISTORY_FULL");
    for (int slot = 1; slot <= count; ++slot) take(next, spec, album, rules, slot, identifier(id), sequence, now);
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "draws");
    if (config.empty()) return;
    fields(config, {"dailyLimit", "schedules"});
    const auto limit = number(config.at("dailyLimit"), 1, 100);
    const auto& schedules = section(config, "schedules");
    if (schedules.empty() || schedules.size() > 16) throw Error("INVALID_SCHEDULE");
    std::set<int> types;
    for (const auto& [id, spec] : schedules.items()) {
        identifier(id);
        fields(spec, {"type", "name", "startsAt", "endsAt", "dailyLimit", "guarantee", "cards",
                      "discover", "duplicate"});
        if (!types.insert(positive(spec.at("type"))).second) throw Error("INVALID_SCHEDULE");
        text(spec.at("name"), 48);
        if (stamp(spec.at("startsAt")) >= stamp(spec.at("endsAt"))) throw Error("INVALID_TIME");
        number(spec.at("dailyLimit"), 1, limit);
        number(spec.at("guarantee"), 1, 100);
        economy::validate_bundle(spec.at("discover"), rules);
        economy::validate_bundle(spec.at("duplicate"), rules);
        const auto bound = reserve(spec);
        if (bound.size() > 8) throw Error("INVALID_ITEMS");
        economy::validate_bundle(bound, rules);
        const auto& cards = section(spec, "cards");
        if (cards.size() < 2 || cards.size() > 32) throw Error("INVALID_CARDS");
        for (const auto& [key, card] : cards.items()) {
            identifier(key);
            fields(card, {"name", "weight"});
            text(card.at("name"), 24);
            number(card.at("weight"), 1, 1000000);
        }
    }
}

Json catalog(const Json& rules) { return section(rules, "draws"); }

Json snapshot(const Json& state, const Json& source, std::int64_t now) {
    const auto& record = section(state, "draws");
    const auto& config = config_for(record, source, now);
    const auto daily = today(record, now);
    auto available = Json::object();
    for (const auto& [id, spec] : config.at("schedules").items()) {
        if (!active(spec, now)) continue;
        const auto& album = section(section(record, "albums"), id);
        if (!album.empty() && album.at("terms") != spec) continue;
        available[id] = {{"left", remaining(daily, config, id)}, {"today", used(daily, id)},
                         {"opened", album.value("opened", false)}, {"wishId", album.value("wishId", 0)},
                         {"progress", album.value("progress", 0)}};
    }
    return {{"sequence", positive(record.value("sequence", Json(1)))}, {"daily", daily.at("count")},
            {"available", available}};
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin) {
    if (action == "draws.pull") fields(args, {"type", "scheduleId", "sequence", "count"});
    else if (action == "draws.open") fields(args, {"type", "scheduleId"});
    else if (action == "draws.wish") fields(args, {"type", "scheduleId", "itemId"});
    else return false;
    if (admin) throw Error("PLAYER_ONLY");
    const auto& previous = section(state, "draws");
    const auto& config = config_for(previous, rules, now);
    const auto& schedules = config.at("schedules");
    const auto id = std::to_string(positive(args.at("scheduleId")));
    if (!schedules.contains(id) || schedules.at(id).at("type") != positive(args.at("type")))
        throw Error("UNKNOWN_SCHEDULE");
    const auto& spec = schedules.at(id);
    if (!active(spec, now)) throw Error("DRAW_CLOSED");
    const auto sequence = positive(previous.value("sequence", Json(1)));
    if (sequence == INT32_MAX) throw Error("HISTORY_FULL");
    auto next = state;
    auto& record = next["draws"];
    if (record.empty()) record = {{"albums", Json::object()}, {"history", Json::array()}};
    auto& albums = record.at("albums");
    if (!albums.contains(id)) {
        if (albums.size() >= max_albums) throw Error("HISTORY_FULL");
        albums[id] = {{"terms", spec}, {"opened", false}, {"wishId", 0}, {"progress", 0},
                      {"total", 0}, {"owned", Json::object()}};
    }
    auto& album = albums.at(id);
    if (album.at("terms") != spec) throw Error("DRAW_RULES_CHANGED");
    record["lastAt"] = now;
    record["daily"] = today(previous, now);
    record["sequence"] = sequence + 1;
    if (action == "draws.open") {
        if (album.at("opened").get<bool>()) throw Error("DRAW_ALREADY_OPEN");
        album["opened"] = true;
    } else if (action == "draws.wish") {
        select(album, spec, args);
    } else {
        pull(next, args, rules, config, id, sequence, now);
    }
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::draws
