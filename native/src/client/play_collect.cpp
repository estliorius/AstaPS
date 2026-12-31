#include "play_commands.hpp"
#include <io/xiaohua/support/json.hpp>

#include <map>

namespace io::xiaohua::client::detail::commands {
namespace {
using Num = std::int64_t;
Num value(const Json& n, Num low = 1, Num high = INT32_MAX) {
    require(n.is_number_unsigned() && n >= low && n <= high);
    return n.get<Num>();
}

Num counter(const Json& source, const std::string& key, Num limit = INT32_MAX) {
    return source.contains(key) ? value(source.at(key), 0, limit) : 0;
}

bool flag(const Json& source, const char* key) {
    const auto& b = source.at(key);
    require(b.is_boolean());
    return b.get<bool>();
}

Num key_id(const std::string& key) {
    std::int32_t n{};
    const auto end = key.data() + key.size();
    const auto [pos, ec] = std::from_chars(key.data(), end, n);
    require(ec == std::errc{} && pos == end && n >= 1 && std::to_string(n) == key);
    return n;
}

Json quantities(const Json& data, std::size_t limit) {
    require(data.is_object() && data.size() <= limit, "COLLECTION_VIEW_LIMIT");
    Json out = Json::object();
    for (const auto& [key, n] : data.items()) out[std::to_string(key_id(key))] = value(n);
    return out;
}

Json album(const Json& record, Num id, Num sequence = 0) {
    const auto& saved = record.at("albums").at(std::to_string(id));
    const auto& terms = saved.at("terms");
    const auto guarantee = value(terms.at("guarantee"), 1, 100);
    const auto total = value(saved.at("total"), 0);
    const auto progress = value(saved.at("progress"), 0, guarantee - 1);
    const auto wish = value(saved.at("wishId"), 0);
    const auto& cards = terms.at("cards");
    require(cards.is_object() && cards.size() >= 2 && cards.size() <= 32);
    require(wish ? cards.contains(std::to_string(wish)) && flag(saved, "opened") : progress == 0);
    Json out{{"free", true}, {"scheduleId", id}, {"type", value(terms.at("type"))},
             {"sequence", value(record.at("sequence"))}, {"opened", flag(saved, "opened")},
             {"wishId", wish}, {"progress", progress}, {"guarantee", guarantee},
             {"total", total}, {"owned", quantities(saved.at("owned"), 32)}};
    Num sum = 0;
    for (const auto& [key, n] : out.at("owned").items()) {
        require(cards.contains(key));
        sum += n.get<Num>();
    }
    require(sum == total);
    auto& results = out["results"] = Json::array();
    const auto& history = record.at("history");
    require(history.is_array() && history.size() <= 50);
    for (const auto& row : history) {
        const auto seq = value(row.at("sequence"));
        if ((sequence && seq != sequence) || value(row.at("scheduleId")) != id) continue;
        const auto slot = value(row.at("slot"), 1, 10);
        const auto item = value(row.at("itemId"));
        require(seq < out.at("sequence") && out.at("owned").contains(std::to_string(item)));
        if (sequence) require(slot == static_cast<Num>(results.size()) + 1);
        results.push_back({{"sequence", seq}, {"slot", slot}, {"itemId", item},
                           {"isNew", flag(row, "isNew")}, {"guaranteed", flag(row, "guaranteed")},
                           {"items", quantities(row.at("items"), 8)}, {"at", value(row.at("at"), 0, UINT32_MAX)}});
    }
    return out;
}

Json exchange_record(const Json& record) {
    Json result{{"version", value(record.at("version"))}, {"savedEnergy", value(record.at("energy"), 0)},
                {"savedAt", value(record.at("lastAt"), 0, UINT32_MAX)},
                {"recoveredAt", value(record.at("recoveredAt"), 0, UINT32_MAX)},
                {"period", value(record.at("daily").at("period"), 0)},
                {"refilled", flag(record.at("daily"), "refilled")}};
    require(result.at("recoveredAt") <= result.at("savedAt"));
    if (record.contains("returning")) {
        const auto& task = record.at("returning");
        const auto target = value(task.at("target"));
        auto& mission = result["returning"] = {{"missionId", value(task.at("missionId"))},
            {"startAt", value(task.at("startAt"), 0, UINT32_MAX)}, {"endsAt", value(task.at("endsAt"), 1, UINT32_MAX)},
            {"target", target}, {"count", value(task.at("count"), 0, target)}, {"claimed", flag(task, "claimed")}};
        require(mission.at("startAt") < mission.at("endsAt"));
    }
    return result;
}

Json goods_page(const Json& state, const Json& config, Num after) {
    const auto& energy = config.at("energy");
    const auto cap = value(energy.at("capacity"));
    const auto initial = value(energy.at("initial"), 0, cap);
    Json out{{"savedEnergy", initial}, {"savedAt", 0}, {"refilled", false}};
    const auto empty = Json::object();
    const auto& record = state.contains("exchange") ? state.at("exchange") : empty;
    if (!record.empty()) out = exchange_record(record);
    const auto& stock = record.empty() ? empty : record.at("stock");
    const auto& bought = record.empty() ? empty : record.at("daily").at("bought");
    require(stock.is_object() && stock.size() <= 4096 && bought.is_object() && bought.size() <= 4096);
    out["version"] = value(config.at("version"));
    out["capacity"] = cap;
    out["seconds"] = value(energy.at("seconds"));
    out["pack"] = value(energy.at("pack"), 1, cap);
    out["refillCost"] = quantities(energy.at("cost"), 64);
    const auto& products = config.at("goods");
    require(products.is_object() && products.size() <= 1024);
    std::map<Num, const Json*> sorted;
    for (const auto& [key, product] : products.items()) sorted.emplace(key_id(key), &product);
    auto& page = out["goods"] = Json::array();
    for (auto it = sorted.upper_bound(after); it != sorted.end(); ++it) {
        if (page.size() == 10) {
            out["next"] = page.back().at("id");
            break;
        }
        const auto& product = *it->second;
        const auto key = std::to_string(it->first);
        const auto shop = value(product.at("shopType")), sheet = value(product.at("sheetId"));
        const auto& window = config.at("shops").at(std::to_string(shop)).at("sheets").at(std::to_string(sheet));
        const auto start = value(window.at("startsAt"), 0, UINT32_MAX);
        const auto end = value(window.at("endsAt"), start + 1, UINT32_MAX);
        const auto limit = value(product.at("stock"));
        page.push_back({{"id", it->first}, {"shop", shop}, {"sheet", sheet}, {"startsAt", start}, {"endsAt", end},
                        {"stock", limit}, {"purchased", counter(stock, key)}, {"bought", counter(bought, key)},
                        {"dailyLimit", value(product.at("dailyLimit"), 1, limit)},
                        {"energy", value(product.at("energy"), 1, cap)},
                        {"cost", quantities(product.at("cost"), 64)}, {"items", quantities(product.at("items"), 64)}});
    }
    return out;
}

Json read_data(const kcp::Response& reply) {
    require(reply.status == 200);
    auto doc = support::document(reply.body, 4 * protocol::max_body_bytes);
    require(doc.at("retcode").is_number_integer() && doc.at("retcode") == 0 && doc.at("data").is_object());
    return std::move(doc.at("data"));
}

std::uint32_t timestamp(const std::string& text) {
    std::uint32_t n{};
    const auto end = text.data() + text.size();
    const auto [pos, ec] = std::from_chars(text.data(), end, n);
    if (ec != std::errc{} || pos != end || std::to_string(n) != text) invalid();
    return n;
}
} // namespace

Command collection(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto id = [&](std::size_t i) { return integer(words.at(i)); };
    if (name == "draws.list" && n == 1) return {name, "GetGachaInfoReq", Json::object(), true, false};
    if (name == "draws.history" && n == 2) return {name, "player", {{"scheduleId", id(1)}}, false, false};
    if (name == "draws.open" && n == 3) return {name, "draws.open", {{"type", id(1)}, {"scheduleId", id(2)}}};
    if (name == "draws.wish" && n == 4)
        return {name, "draws.wish", {{"type", id(1)}, {"scheduleId", id(2)}, {"itemId", integer(words[3], 0)}}};
    if (name == "draws.pull" && n == 5)
        return {name, "draws.pull", {{"type", id(1)}, {"scheduleId", id(2)},
                                     {"count", integer(words[3], 1, 10)}, {"sequence", id(4)}}};
    if (name == "exchange.list" && (n == 1 || n == 2))
        return {name, "catalog", {{"after", n == 2 ? integer(words[1], 0) : 0}}, false, false};
    if (name == "exchange.buy" && n == 5)
        return {name, "exchange.buy", {{"goodsId", id(1)}, {"count", integer(words[2], 1, 10000)},
                                       {"version", id(3)}, {"purchased", integer(words[4], 0)}}};
    if (name == "exchange.refill" && n == 1) return {name, "exchange.refill", Json::object()};
    if (name == "exchange.claim" && n == 3)
        return {name, "exchange.claim", {{"missionId", id(1)}, {"startAt", timestamp(words[2])}}};
    invalid();
}

Json draw_listing(const Json& primary) {
    Json out{{"free", true}, {"sequence", value(primary.at("gacha_random"))},
             {"daily", counter(primary, "daily_gacha_times", 100)}, {"schedules", Json::array()}};
    if (!primary.contains("gacha_info_list")) return out;
    const auto& pages = primary.at("gacha_info_list");
    require(pages.is_array() && pages.size() <= 16);
    std::set<Num> schedules, types;
    for (const auto& spec : pages) {
        const auto schedule = value(spec.at("schedule_id")), type = value(spec.at("gacha_type"));
        require(schedules.insert(schedule).second && types.insert(type).second);
        const auto& items = spec.at("wish_item_id_list");
        require(items.is_array() && items.size() >= 2 && items.size() <= 32 && flag(spec, "is_wish_item_enabled"));
        std::set<Num> cards;
        for (const auto& item : items) require(cards.insert(value(item)).second);
        const auto guarantee = value(spec.at("wish_max_progress"), 1, 100);
        const auto wish = counter(spec, "wish_item_id");
        const auto progress = counter(spec, "wish_progress", guarantee - 1);
        const auto limit = value(spec.at("gacha_times_limit"), 1, 100);
        const auto today = counter(spec, "cur_schedule_daily_gacha_times", 100);
        const auto opened = !spec.contains("is_new_wish") || !flag(spec, "is_new_wish");
        require(wish ? opened && cards.contains(wish) : progress == 0);
        const auto left = counter(spec, "left_gacha_times", limit);
        require(today <= out.at("daily") && (left == 0 || today + left <= limit));
        out["schedules"].push_back({{"type", type}, {"id", schedule}, {"cards", cards}, {"opened", opened},
            {"wishId", wish}, {"progress", progress}, {"guarantee", guarantee},
            {"limit", limit}, {"today", today}, {"left", left}});
    }
    return out;
}

Json collection_result(const Command& cmd, const Json& state) {
    const auto& args = cmd.args;
    if (cmd.name.starts_with("draws.")) {
        const auto sequence = args.value("sequence", Num{});
        auto result = album(state.at("draws"), args.at("scheduleId").get<Num>(), sequence);
        require(result.at("type") == args.at("type"));
        if (cmd.name == "draws.open") require(result.at("opened") == true);
        if (cmd.name == "draws.wish") require(result.at("wishId") == args.at("itemId"));
        if (cmd.name == "draws.pull") {
            require(result.at("sequence") == sequence + 1 &&
                    result.at("results").size() == args.at("count").get<std::size_t>());
        } else result.erase("results");
        return {{"draws", std::move(result)}};
    }
    const auto& record = state.at("exchange");
    auto result = exchange_record(record);
    if (cmd.name == "exchange.buy") {
        const auto id = args.at("goodsId").get<Num>();
        const auto purchased = value(record.at("stock").at(std::to_string(id)));
        require(result.at("version") == args.at("version") &&
                purchased == args.at("purchased").get<Num>() + args.at("count").get<Num>());
        result["goodsId"] = id;
        result["purchased"] = purchased;
    } else if (cmd.name == "exchange.refill") require(result.at("refilled") == true);
    else {
        const auto& mission = result.at("returning");
        require(mission.at("missionId") == args.at("missionId") &&
                mission.at("startAt") == args.at("startAt") && mission.at("claimed") == true);
    }
    return {{"exchange", std::move(result)}};
}

Json read_catalog(const ReadView& read) {
    return read_data(read(ViewKind::catalog));
}

Json read_player(std::uint32_t uid, std::int64_t revision, const ReadView& read) {
    const auto reply = read(ViewKind::player);
    auto player = read_data(reply);
    require(value(player.at("uid")) == uid, "PLAYER_UID_MISMATCH");
    require(reply.revision && *reply.revision >= 0 && player.at("version").is_number_unsigned() &&
            player.at("version") == *reply.revision, "INVALID_REVISION");
    if (*reply.revision != revision) throw Rejected{"VERSION_CHANGED", true};
    require(player.at("state").is_object());
    return std::move(player.at("state"));
}

Json collection_view(const Command& cmd, std::uint32_t uid, std::int64_t revision, const ReadView& read) {
    try {
        const auto state = read_player(uid, revision, read);
        if (cmd.name == "draws.history") {
            const auto id = cmd.args.at("scheduleId").get<Num>();
            if (!state.contains("draws") || !state.at("draws").at("albums").contains(std::to_string(id)))
                throw Rejected{"DRAW_ALBUM_EMPTY"};
            return {{"draws", album(state.at("draws"), id)}};
        }
        const auto catalog = read_catalog(read);
        if (!catalog.contains("exchange") || catalog.at("exchange").empty()) throw Rejected{"EXCHANGE_DISABLED"};
        return {{"exchange", goods_page(state, catalog.at("exchange"), cmd.args.at("after").get<Num>())}};
    } catch (const Failure& error) {
        if (std::string_view(error.code) == "UNAUTHORIZED") throw;
        throw Rejected{error.code};
    } catch (const Json::exception&) {
        throw Rejected{"INVALID_COLLECTION_DATA"};
    } catch (const std::invalid_argument&) {
        throw Rejected{"INVALID_COLLECTION_DATA"};
    }
}
} // namespace io::xiaohua::client::detail::commands
