#include <io/xiaohua/domain/exchange.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "quantities.hpp"

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::exchange {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_goods = 1024;
constexpr std::size_t max_history = 4096;

std::string key(const Json& n) { return std::to_string(positive(n)); }
std::int64_t stamp(const Json& value) { return number(value, 0, UINT32_MAX); }
bool open(const Json& sheet, std::int64_t now) {
    return stamp(sheet.at("startsAt")) <= now && now < stamp(sheet.at("endsAt"));
}

bool listed(const Json& config, const Json& goods, std::int64_t now) {
    const auto& shop = config.at("shops").at(key(goods.at("shopType")));
    return open(shop.at("sheets").at(key(goods.at("sheetId"))), now);
}

const Json& settings(const Json& state, const Json& source, std::int64_t now) {
    const auto& config = section(source, "exchange");
    if (config.empty()) throw Error("EXCHANGE_DISABLED");
    if (now < 0 || now > UINT32_MAX) throw Error("INVALID_TIME");
    const auto& record = section(state, "exchange");
    if (!record.empty()) {
        if (stamp(record.at("lastAt")) > now) throw Error("CLOCK_ROLLBACK");
        if (positive(record.at("version")) > positive(config.at("version"))) throw Error("EXCHANGE_STALE");
    }
    return config;
}

// Keep fractional progress after spending. Time spent at the cap is discarded
// so it cannot be cashed out by submitting consecutive purchases.
void replenish(Json& record, const Json& energy, std::int64_t now) {
    const auto capacity = positive(energy.at("capacity"));
    const auto seconds = positive(energy.at("seconds"));
    const auto base = stamp(record.at("recoveredAt"));
    if (base > stamp(record.at("lastAt"))) throw Error("CLOCK_ROLLBACK");
    const auto steps = (now - base) / seconds;
    const auto balance = number(record.at("energy")) + steps;
    record["energy"] = std::min<std::int64_t>(capacity, balance);
    record["recoveredAt"] = balance >= capacity ? now : base + steps * seconds;
}

void visit(Json& record, const Json& config, std::int64_t now, bool admin) {
    const auto& energy = config.at("energy");
    if (record.empty()) {
        record = {{"energy", energy.at("initial")}, {"recoveredAt", now}, {"stock", Json::object()}};
    } else {
        replenish(record, energy, now);
        const auto& spec = section(config, "returning");
        if (!admin && !spec.empty() && now - stamp(record.at("lastAt")) >= positive(spec.at("idleSeconds"))) {
            const auto end = now + positive(spec.at("duration"));
            if (end > UINT32_MAX) throw Error("INVALID_TIME");
            record["returning"] = {{"missionId", spec.at("missionId")}, {"startAt", now}, {"endsAt", end},
                                   {"count", 0}, {"target", spec.at("target")}, {"claimed", false},
                                   {"items", spec.at("items")}, {"version", config.at("version")}};
        }
    }
    const auto day = economy::period(now, "daily");
    const auto& daily = section(record, "daily");
    if (!daily.empty() && number(daily.at("period")) > day) throw Error("CLOCK_ROLLBACK");
    if (daily.empty() || number(daily.at("period")) < day)
        record["daily"] = {{"period", day}, {"refilled", false}, {"bought", Json::object()}};
    record["version"] = config.at("version");
    record["lastAt"] = now;
}

bool live(const Json& task, const Json& config, std::int64_t now) {
    const auto& spec = section(config, "returning");
    return !task.empty() && !spec.empty() && task.at("version") == config.at("version") &&
           task.at("missionId") == spec.at("missionId") && task.at("target") == spec.at("target") &&
           task.at("items") == spec.at("items") && stamp(task.at("startAt")) <= now &&
           now < stamp(task.at("endsAt"));
}

void refill(Json& next, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {});
    auto& record = next.at("exchange");
    auto& daily = record.at("daily");
    if (daily.at("refilled").get<bool>()) throw Error("LIMIT_REACHED");
    bool active = false, in_stock = false;
    for (const auto& [id, goods] : config.at("goods").items()) {
        if (!listed(config, goods, now)) continue;
        active = true;
        if (number(record.at("stock").value(id, Json(0))) < positive(goods.at("stock"))) {
            in_stock = true;
            break;
        }
    }
    if (!active) throw Error("EXCHANGE_CLOSED");
    if (!in_stock) throw Error("EXCHANGE_SOLD_OUT");
    const auto& energy = config.at("energy");
    const auto balance = number(record.at("energy")) + positive(energy.at("pack"));
    const auto cap = positive(energy.at("capacity"));
    if (balance > cap) throw Error("EXCHANGE_FULL");
    economy::consume(next, energy.at("cost"));
    record["energy"] = balance;
    if (balance == cap) record["recoveredAt"] = now;
    daily["refilled"] = true;
}

void purchase(Json& next, const Json& args, const Json& rules, const Json& config,
              std::int64_t now, bool admin, Signals& signals) {
    fields(args, {"version", "goodsId", "count", "purchased"});
    if (positive(args.at("version")) != config.at("version")) throw Error("EXCHANGE_STALE");
    const auto id = key(args.at("goodsId"));
    const auto count = number(args.at("count"), 1, 10000);
    if (!config.at("goods").contains(id)) throw Error("UNKNOWN_OFFER");
    const auto& goods = config.at("goods").at(id);
    if (!listed(config, goods, now)) throw Error("EXCHANGE_CLOSED");
    auto& record = next.at("exchange");
    auto& stock = record.at("stock");
    auto& bought = record.at("daily").at("bought");
    const auto used = number(stock.value(id, Json(0)));
    if (number(args.at("purchased")) != used) throw Error("EXCHANGE_STALE");
    if (!stock.contains(id) && stock.size() >= max_history) throw Error("HISTORY_FULL");
    if (used + count > positive(goods.at("stock"))) throw Error("EXCHANGE_SOLD_OUT");
    const auto today = number(bought.value(id, Json(0))) + count;
    if (today > positive(goods.at("dailyLimit"))) throw Error("LIMIT_REACHED");
    const auto left = number(record.at("energy")) - count * positive(goods.at("energy"));
    if (left < 0) throw Error("EXCHANGE_ENERGY");
    economy::consume(next, quantities::total(goods.at("cost"), count));
    economy::grant(next, quantities::total(goods.at("items"), count), rules);
    record["energy"] = left;
    stock[id] = used + count;
    bought[id] = today;
    if (admin) return;
    if (live(section(record, "returning"), config, now)) {
        auto& task = record.at("returning");
        if (!task.at("claimed").get<bool>())
            task["count"] = std::min(number(task.at("target")), number(task.at("count")) + count);
    }
    signals.push_back({"exchange.buy", identifier(id), static_cast<std::int32_t>(count)});
}

void claim(Json& next, const Json& args, const Json& rules, const Json& config, std::int64_t now) {
    fields(args, {"missionId", "startAt"});
    auto& record = next.at("exchange");
    if (!live(section(record, "returning"), config, now)) throw Error("EXCHANGE_MISSION");
    auto& task = record.at("returning");
    if (positive(args.at("missionId")) != task.at("missionId") || stamp(args.at("startAt")) != stamp(task.at("startAt")))
        throw Error("EXCHANGE_MISSION");
    if (task.at("claimed").get<bool>()) throw Error("EXCHANGE_CLAIMED");
    if (number(task.at("count")) < positive(task.at("target"))) throw Error("EXCHANGE_NOT_READY");
    economy::grant(next, task.at("items"), rules);
    task["claimed"] = true;
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "exchange");
    if (config.empty()) return;
    fields(config, {"version", "energy", "shops", "goods"}, {"returning"});
    positive(config.at("version"));
    const auto& energy = config.at("energy");
    fields(energy, {"capacity", "initial", "seconds", "pack", "cost"});
    const auto capacity = positive(energy.at("capacity"));
    // An old save must always be able to start the clock with a refill.
    const auto pack = number(energy.at("pack"), 1, capacity);
    number(energy.at("initial"), 0, capacity - pack);
    positive(energy.at("seconds"));
    economy::validate_bundle(energy.at("cost"), rules);

    const auto& shops = section(config, "shops");
    const auto& goods = section(config, "goods");
    if (shops.empty() || shops.size() > 32 || goods.empty() || goods.size() > max_goods)
        throw Error("INVALID_EXCHANGE");
    std::set<std::pair<std::string, std::string>> unused;
    for (const auto& [shop_id, shop] : shops.items()) {
        identifier(shop_id);
        fields(shop, {"name", "sheets"});
        text(shop.at("name"), 64);
        const auto& pages = section(shop, "sheets");
        if (pages.empty() || pages.size() > 32) throw Error("INVALID_EXCHANGE");
        for (const auto& [id, page] : pages.items()) {
            identifier(id);
            fields(page, {"name", "startsAt", "endsAt"});
            text(page.at("name"), 64);
            if (stamp(page.at("startsAt")) >= stamp(page.at("endsAt"))) throw Error("INVALID_TIME");
            unused.emplace(shop_id, id);
        }
    }
    for (const auto& [id, item] : goods.items()) {
        identifier(id);
        fields(item, {"shopType", "sheetId", "name", "energy", "cost", "items", "dailyLimit", "stock"});
        text(item.at("name"), 64);
        const auto shop = key(item.at("shopType")), sheet = key(item.at("sheetId"));
        if (!shops.contains(shop) || !shops.at(shop).at("sheets").contains(sheet)) throw Error("UNKNOWN_SHOP");
        unused.erase({shop, sheet});
        number(item.at("energy"), 1, capacity);
        number(item.at("dailyLimit"), 1, positive(item.at("stock")));
        economy::validate_bundle(item.at("cost"), rules);
        economy::validate_bundle(item.at("items"), rules);
        for (const auto& [input, amount] : item.at("cost").items())
            if (item.at("items").contains(input)) throw Error("INVALID_EXCHANGE");
    }
    if (!unused.empty()) throw Error("INVALID_EXCHANGE");
    if (config.contains("returning")) {
        const auto& spec = config.at("returning");
        fields(spec, {"missionId", "duration", "idleSeconds", "target", "items"});
        positive(spec.at("missionId"));
        const auto idle = number(spec.at("idleSeconds"), 86400, 365 * 86400);
        number(spec.at("duration"), 1, idle);
        positive(spec.at("target"));
        economy::validate_bundle(spec.at("items"), rules);
    }
}

Json catalog(const Json& rules) { return section(rules, "exchange"); }

Json sheets(const Json& state, const Json& source, std::int64_t now, std::int32_t shop_type) {
    const auto& shops = settings(state, source, now).at("shops");
    if (shop_type && !shops.contains(std::to_string(shop_type))) throw Error("UNKNOWN_SHOP");
    auto result = Json::object();
    for (const auto& [id, shop] : shops.items()) {
        if (shop_type && shop_type != identifier(id)) continue;
        for (const auto& [sheet, page] : shop.at("sheets").items())
            if (open(page, now)) result[id][sheet] = page;
    }
    return result;
}

Json mission(const Json& state, const Json& source, std::int64_t now) {
    const auto& config = settings(state, source, now);
    const auto& task = section(section(state, "exchange"), "returning");
    if (!live(task, config, now) || task.at("claimed").get<bool>()) return Json::object();
    return task;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "exchange.buy" && action != "exchange.refill" && action != "exchange.claim") return false;
    const auto& config = settings(state, rules, now);
    auto next = state;
    visit(next["exchange"], config, now, admin);
    if (action == "exchange.refill") refill(next, args, config, now);
    else if (action == "exchange.claim") claim(next, args, rules, config, now);
    else purchase(next, args, rules, config, now, admin, signals);
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::exchange
