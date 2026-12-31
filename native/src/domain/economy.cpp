#include <io/xiaohua/domain/economy.hpp>

#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <chrono>
#include <utility>

namespace io::xiaohua::domain::economy {
namespace {

const Json empty = Json::object();
constexpr std::size_t max_items = 128;
constexpr std::size_t max_offers = 4096;
constexpr std::size_t max_mail = 500;
constexpr std::int64_t max_time = 253402300799; // Last second of 9999 UTC.

using rule_data::fields;
using rule_data::section;

struct Limits {
    std::size_t slots = 4096;
    std::int64_t stack = INT32_MAX;
    std::size_t mail = 100;

    explicit Limits(const Json& config) {
        if (config.contains("slots")) slots = number(config.at("slots"), 1, 65536);
        if (config.contains("stackLimit")) stack = positive(config.at("stackLimit"));
        if (config.contains("mailLimit")) mail = number(config.at("mailLimit"), 1, max_mail);
    }
};

void check_items(const Json& items, const Limits& limits, bool allow_empty = false) {
    if (!items.is_object() || (!allow_empty && items.empty()) || items.size() > max_items) {
        throw Error("INVALID_ITEMS");
    }
    if (items.size() > limits.slots) throw Error("INVENTORY_FULL");
    for (const auto& [id, count] : items.items()) {
        identifier(id);
        if (positive(count) > limits.stack) throw Error("STACK_LIMIT");
    }
}

// Work on a private bag. Inputs must be affordable before applying any outputs.
// Evaluate capacity after debits so a purchase can free its own slot.
void exchange(Json& state, const Json& cost, const Json& items, std::int64_t count, const Limits& limits) {
    auto& bag = state.at("inventory");
    if (!bag.is_object()) throw Error("INVALID_INVENTORY");
    Json next = bag;
    for (const auto& [id, units] : cost.items()) {
        const auto it = next.find(id);
        const auto price = count * positive(units);
        const auto current = it == next.end() ? 0 : positive(*it);
        if (current < price) throw Error("INSUFFICIENT_ITEMS");
        const auto left = current - price;
        if (left == 0) next.erase(it);
        else *it = left;
    }
    for (const auto& [id, units] : items.items()) {
        const auto it = next.find(id);
        const auto current = it == next.end() ? 0 : positive(*it);
        const auto balance = current + count * positive(units);
        if (balance > limits.stack) throw Error("STACK_LIMIT");
        next[id] = balance;
    }
    // Administrators can still remove excess stock after a capacity reduction.
    if (!items.empty() && next.size() > limits.slots) throw Error("INVENTORY_FULL");
    bag.swap(next);
}

} // namespace

// A day starts at 04:00 UTC+8. Shift the UTC clock by four hours before
// calculating calendar boundaries, independently of the host time zone.
std::int64_t period(std::int64_t now, std::string_view refresh) {
    using namespace std::chrono;
    if (refresh == "never") return 0;
    const auto date = floor<days>(sys_seconds{seconds(now)} + hours(4));
    if (refresh == "daily") return date.time_since_epoch().count();
    if (refresh == "weekly") return (date.time_since_epoch().count() + 3) / 7; // Epoch was Thursday.
    if (refresh == "monthly") {
        const year_month_day calendar{date};
        return (int(calendar.year()) - 1970) * 12 + unsigned(calendar.month()) - 1;
    }
    throw Error("INVALID_REFRESH");
}

namespace {
void trade(Json& state, const Json& args, const Json& config, std::int64_t now, const char* table) {
    fields(args, {"id"}, {"count"});
    const auto id = std::to_string(positive(args.at("id")));
    const auto count = args.contains("count") ? number(args.at("count"), 1, 10000) : 1;
    const auto& offers = section(config, table);
    if (!offers.contains(id)) throw Error("UNKNOWN_OFFER");
    const auto& offer = offers.at(id);

    Json counter;
    if (offer.contains("limit")) {
        const auto& history = section(state, table);
        const auto current = period(now, offer.value("refresh", "never"));
        std::int64_t used = 0;
        if (history.contains(id)) {
            const auto& previous = history.at(id);
            const auto last = number(previous.at("period"));
            if (last > current) throw Error("CLOCK_ROLLBACK");
            if (last == current) used = positive(previous.at("count"));
        } else if (history.size() >= max_offers) {
            throw Error("HISTORY_FULL");
        }
        if (used + count > positive(offer.at("limit"))) throw Error("LIMIT_REACHED");
        counter = {{"period", current}, {"count", used + count}};
    }

    // Offers are validated once at startup. The client supplies only the ID and quantity.
    exchange(state, offer.at("cost"), offer.at("items"), count, Limits(config));
    if (!counter.is_null()) state[table][id] = std::move(counter);
}

void use_item(Json& state, const Json& args, const Json& config) {
    fields(args, {"id"}, {"count", "option"});
    const auto key = std::to_string(positive(args.at("id")));
    const auto count = number(args.value("count", Json(1)), 1, 10000);
    const auto& table = section(config, "usable");
    if (!table.contains(key)) throw Error("ITEM_NOT_USABLE");
    const auto& offer = table.at(key);
    const auto& output = [&]() -> const Json& {
        if (offer.contains("items")) {
            if (args.contains("option")) throw Error("INVALID_ITEM_OPTION");
            return offer.at("items");
        }
        if (!args.contains("option")) throw Error("ITEM_OPTION_REQUIRED");
        const auto option = std::to_string(positive(args.at("option")));
        const auto& choices = offer.at("choices");
        if (!choices.contains(option)) throw Error("INVALID_ITEM_OPTION");
        return choices.at(option);
    }();
    exchange(state, {{key, 1}}, output, count, Limits(config));
}

void daily(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {});
    if (!config.contains("daily")) throw Error("DAILY_DISABLED");
    const auto today = period(now, "daily");
    if (state.contains("dailyDay") && number(state.at("dailyDay")) >= today) {
        throw Error("DAILY_ALREADY_CLAIMED");
    }
    exchange(state, empty, config.at("daily"), 1, Limits(config));
    state["dailyDay"] = today;
}

std::int64_t expiry(const Json& mail) {
    return number(mail.at("expiresAt"), 1, max_time);
}

// A persisted ID must identify exactly one delivery, including after deletion.
// Reject corrupted or reordered records rather than risk granting twice.
Json& checked_mailbox(Json& state) {
    auto& mailbox = state.at("mail");
    if (!mailbox.is_array() || mailbox.size() > max_mail) throw Error("INVALID_MAILBOX");
    std::int32_t previous = 0;
    for (const auto& entry : mailbox) {
        const auto id = positive(entry.at("id"));
        if (id <= previous) throw Error("INVALID_MAILBOX");
        previous = id;
    }
    return mailbox;
}

void send(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"title", "content"}, {"sender", "ttl", "items"});
    const Limits limits(config);
    const auto& items = args.contains("items") ? args.at("items") : empty;
    check_items(items, limits, true);
    const auto ttl = args.contains("ttl") ? number(args.at("ttl"), 1, 365 * 86400) : 7 * 86400;
    if (now > max_time - ttl) throw Error("INVALID_TIME");

    auto& mailbox = checked_mailbox(state);
    const auto last = state.contains("lastMailId") ? number(state.at("lastMailId")) : 0;
    if (last == INT32_MAX) throw Error("MAIL_ID_EXHAUSTED");
    if (!mailbox.empty() && positive(mailbox.back().at("id")) > last) throw Error("INVALID_MAILBOX");

    Json message = {
        {"id", last + 1}, {"title", text(args.at("title"), 100)},
        {"content", text(args.at("content"), 2048, true)},
        {"sender", args.contains("sender") ? text(args.at("sender"), 48) : "Server"},
        {"items", items}, {"sentAt", now}, {"expiresAt", now + ttl},
        {"read", false}, {"claimed", false}
    };
    // Never evict live mail, even when an operator reduces the configured capacity.
    auto& entries = mailbox.get_ref<Json::array_t&>();
    const auto expired = [now](const Json& message) { return now >= expiry(message); };
    const auto removed = std::count_if(entries.begin(), entries.end(), expired);
    if (entries.size() - removed >= limits.mail) throw Error("MAILBOX_FULL");
    std::erase_if(entries, expired);
    mailbox.push_back(std::move(message));
    state["lastMailId"] = last + 1;
}

void update_mail(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    if (action == "mail.star") fields(args, {"id", "starred"});
    else fields(args, {"id"});
    const auto id = positive(args.at("id"));
    auto& mailbox = checked_mailbox(state);
    auto it = std::find_if(mailbox.begin(), mailbox.end(), [id](const Json& mail) {
        return positive(mail.at("id")) == id;
    });
    if (it == mailbox.end()) throw Error("MAIL_NOT_FOUND");

    auto& message = *it;
    const bool expired = now >= expiry(message);
    const bool claimed = message.at("claimed").get<bool>();
    const auto& items = message.at("items");
    if (action == "mail.delete") {
        if (!expired && !claimed && !items.empty()) throw Error("MAIL_UNCLAIMED");
        mailbox.erase(it);
        return;
    }
    if (expired) throw Error("MAIL_EXPIRED");
    if (now < number(message.at("sentAt"), 0, max_time)) throw Error("CLOCK_ROLLBACK");
    if (action == "mail.star") {
        if (!args.at("starred").is_boolean()) throw Error("INVALID_STAR");
        message["starred"] = args.at("starred");
        return;
    }
    if (action == "mail.claim") {
        if (claimed) throw Error("MAIL_ALREADY_CLAIMED");
        if (items.empty()) throw Error("MAIL_NO_ATTACHMENTS");
        grant(state, items, rules);
        message["claimed"] = true;
    }
    message["read"] = true;
}

} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& config = section(rules, "economy");
    fields(config, {}, {"slots", "stackLimit", "mailLimit", "shop", "recipes", "daily", "usable"});
    const Limits limits(config);
    if (config.contains("daily")) check_items(config.at("daily"), limits);
    const auto& usable = section(config, "usable");
    if (usable.size() > max_offers) throw Error("TOO_MANY_OFFERS");
    for (const auto& [id, offer] : usable.items()) {
        identifier(id);
        fields(offer, {}, {"items", "choices"});
        if (offer.size() != 1) throw Error("INVALID_USABLE");
        if (offer.contains("items")) {
            check_items(offer.at("items"), limits);
            continue;
        }
        const auto& choices = section(offer, "choices");
        if (choices.empty() || choices.size() > 32) throw Error("INVALID_ITEM_CHOICES");
        for (const auto& [index, items] : choices.items()) {
            identifier(index);
            check_items(items, limits);
        }
    }
    for (auto key : {"shop", "recipes"}) {
        const auto& table = section(config, key);
        if (table.size() > max_offers) throw Error("TOO_MANY_OFFERS");
        for (const auto& [id, offer] : table.items()) {
            identifier(id);
            fields(offer, {"cost", "items"}, {"limit", "refresh"});
            check_items(offer.at("cost"), limits);
            check_items(offer.at("items"), limits);
            if (offer.contains("limit")) positive(offer.at("limit"));
            if (offer.contains("refresh")) {
                if (!offer.contains("limit") || !offer.at("refresh").is_string()) {
                    throw Error("INVALID_REFRESH");
                }
                period(0, offer.at("refresh").get_ref<const std::string&>());
            }
        }
    }
}

Json catalog(const Json& rules) {
    const auto& config = section(rules, "economy");
    const Limits limits(config);
    Json result = {{"slots", limits.slots}, {"stackLimit", limits.stack}, {"mailLimit", limits.mail},
                   {"shop", section(config, "shop")}, {"recipes", section(config, "recipes")}};
    if (config.contains("usable")) result["usable"] = config.at("usable");
    if (config.contains("daily")) result["daily"] = config.at("daily");
    return result;
}

void validate_bundle(const Json& items, const Json& rules, bool allow_empty) {
    check_items(items, Limits(section(rules, "economy")), allow_empty);
}

void consume(Json& state, const Json& cost) {
    check_items(cost, Limits(empty));
    exchange(state, cost, empty, 1, Limits(empty));
}

void grant(Json& state, const Json& items, const Json& rules) {
    const Limits limits(section(rules, "economy"));
    check_items(items, limits, true);
    if (!items.empty()) exchange(state, empty, items, 1, limits);
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin) {
    const auto& config = section(rules, "economy");
    if (action == "inventory.give" || action == "inventory.take" || action == "inventory.discard") {
        if (!admin && action != "inventory.discard") throw Error("ADMIN_REQUIRED");
        fields(args, {"items"});
        const auto& items = args.at("items");
        if (action == "inventory.give") {
            if (items.empty()) throw Error("INVALID_ITEMS");
            grant(state, items, rules);
        } else {
            consume(state, items);
        }
        return true;
    }
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    if (action == "mail.send") {
        if (!admin) throw Error("ADMIN_REQUIRED");
        send(state, args, config, now);
    } else if (action == "mail.read" || action == "mail.star" || action == "mail.delete" || action == "mail.claim") {
        update_mail(state, action, args, rules, now);
    } else if (action == "shop.buy" || action == "craft") {
        trade(state, args, config, now, action == "shop.buy" ? "shop" : "recipes");
    } else if (action == "item.use") {
        use_item(state, args, config);
    } else if (action == "daily.claim") {
        daily(state, args, config, now);
    } else {
        return false;
    }
    return true;
}

} // namespace io::xiaohua::domain::economy
