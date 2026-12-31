#include <io/xiaohua/domain/economy.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace io::xiaohua::domain;

namespace {

[[noreturn]] void fail(const char* expression, int line) {
    std::cerr << "economy.cpp:" << line << ": check failed: " << expression << std::endl;
    std::abort();
}

#define CHECK(condition) do { if (!(condition)) fail(#condition, __LINE__); } while (false)

void reject(auto operation, std::string_view code = {}) {
    try {
        operation();
    } catch (const Error& error) {
        if (!code.empty() && error.what() != code) {
            std::cerr << "Expected " << code << ", got " << error.what() << '\n';
            fail("wrong error", __LINE__);
        }
        return;
    }
    fail("expected a domain error", __LINE__);
}

struct Player {
    Json state = {{"inventory", Json::object()}, {"mail", Json::array()}};
    Json rules = Json::object();
    std::int64_t now = 100;

    void act(std::string_view name, const Json& args, bool admin = false) {
        CHECK(economy::apply(state, name, args, rules, now, admin));
    }

    void denied(std::string_view name, const Json& args, std::string_view code, bool admin = false) {
        const auto snapshot = state;
        reject([&] { act(name, args, admin); }, code);
        CHECK(snapshot == state);
    }

    void give(const Json& items) { act("inventory.give", {{"items", items}}, true); }
    void take(const Json& items) { act("inventory.take", {{"items", items}}, true); }
};

const Json first = {{"id", 1}};

void usable_items() {
    Player p;
    auto& config = p.rules["economy"];
    config["usable"] = Json::parse(R"({
        "1":{"items":{"10":2}},
        "2":{"choices":{"1":{"10":3},"2":{"11":1}}}
    })");
    economy::validate(p.rules);
    CHECK(economy::catalog(p.rules).at("usable") == config.at("usable"));
    config["usable"]["1"]["choices"] = Json::object();
    reject([&] { economy::validate(p.rules); }, "INVALID_USABLE");
    config["usable"]["1"].erase("choices");
    p.give({{"1", 2}, {"2", 2}});
    p.denied("item.use", {{"id", 3}}, "ITEM_NOT_USABLE");
    p.denied("item.use", {{"id", 1}, {"option", 1}}, "INVALID_ITEM_OPTION");
    p.denied("item.use", {{"id", 2}}, "ITEM_OPTION_REQUIRED");
    p.denied("item.use", {{"id", 2}, {"option", 3}}, "INVALID_ITEM_OPTION");
    p.denied("item.use", {{"id", 1}, {"count", 0}}, "OUT_OF_RANGE");
    p.denied("item.use", {{"id", 1}, {"items", {{"15", 100}}}}, "INVALID_FIELDS");
    config["slots"] = 2;
    p.denied("item.use", {{"id", 1}}, "INVENTORY_FULL");
    p.act("item.use", {{"id", 1}, {"count", 2}});
    CHECK(p.state.at("inventory") == Json({{"10", 4}, {"2", 2}}));
    config["stackLimit"] = 6;
    p.denied("item.use", {{"id", 2}, {"option", 1}}, "STACK_LIMIT");
    p.act("item.use", {{"id", 2}, {"count", 2}, {"option", 2}});
    CHECK(p.state.at("inventory") == Json({{"10", 4}, {"11", 2}}));
}

void defaults_and_authority() {
    Player p;
    economy::validate(p.rules);
    const auto initial = p.state;
    CHECK(!economy::apply(p.state, "other.action", Json::object(), p.rules, p.now, false));
    CHECK(p.state == initial);
    auto catalog = economy::catalog(p.rules);
    CHECK(catalog.at("shop").empty() && catalog.at("recipes").empty() && !catalog.contains("daily"));
    for (auto name : {"inventory.give", "inventory.take", "mail.send"}) {
        p.denied(name, {{"items", {{"1", 1}}}}, "ADMIN_REQUIRED");
    }
    p.denied("shop.buy", first, "UNKNOWN_OFFER");
    p.denied("craft", first, "UNKNOWN_OFFER");
    p.denied("daily.claim", Json::object(), "DAILY_DISABLED");
    economy::grant(p.state, Json::object(), p.rules);
    CHECK(p.state == initial);
    economy::grant(p.state, {{"2147483647", INT32_MAX}}, p.rules);
    const auto before = p.state;
    reject([&] { economy::grant(p.state, {{"1", 1}, {"2147483647", 1}}, p.rules); }, "STACK_LIMIT");
    CHECK(p.state == before);
    p.take({{"2147483647", INT32_MAX}});
    CHECK(p.state == initial);

    for (auto id : {"-1", "+1", "0", "", "01", " 2", "1 ", "1.0", "2a", "2147483648"}) {
        p.denied("inventory.give", {{"items", {{id, 1}}}}, "INVALID_ID", true);
    }
    for (const auto& qty : Json::array({0, -1, 1.0, "2", true, nullptr, UINT64_MAX, INT32_MAX + 1LL})) {
        p.denied("inventory.give", {{"items", {{"1", qty}}}}, "", true);
        p.denied("inventory.take", {{"items", {{"1", qty}}}}, "", true);
    }
    Json oversized = Json::object();
    for (int i = 1; i <= 129; ++i) oversized[std::to_string(i)] = 1;
    for (const auto& items : Json::array({Json::object(), Json::array(), oversized, nullptr, 1})) {
        p.denied("inventory.give", {{"items", items}}, "INVALID_ITEMS", true);
    }
    p.give({{"1", 2}, {"2", 1}});
    p.denied("inventory.take", {{"items", {{"1", 1}, {"2", 2}}}}, "INSUFFICIENT_ITEMS", true);
    p.rules["economy"] = {{"slots", 1}, {"stackLimit", 1}};
    p.take({{"1", 2}, {"2", 1}});
    CHECK(p.state == initial);
}

Json example() {
    const auto folder = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream file(folder / "examples" / "economy.json");
    CHECK(file.good());
    auto rules = Json::parse(file);
    economy::validate(rules);
    return rules;
}

void validate_rules() {
    const auto good = example();
    CHECK(economy::catalog(good) == good.at("economy"));
    for (Json bad : Json::array({nullptr, false, 1, Json::array(), {{"typo", 1}},
                                 {{"stackLimit", UINT64_MAX}}, {{"slots", 0}}, {{"mailLimit", 501}},
                                 {{"daily", Json::object()}}, {{"recipes", Json::array()}},
                                 {{"daily", {{"01", 2}}}}, {{"shop", {{"1", Json::object()}}}}})) {
        reject([&] { economy::validate({{"economy", bad}}); });
    }
    auto invalid_offer = [&](const Json& patch) {
        Json rules = good;
        rules["economy"]["shop"]["1"].update(patch);
        reject([&] { economy::validate(rules); });
    };
    invalid_offer({{"cost", Json::object()}});
    invalid_offer({{"cost", {{"42", -1}}}});
    invalid_offer({{"items", {{"43", 101}}}});
    invalid_offer({{"limit", 0}});
    invalid_offer({{"refresh", true}});
    invalid_offer({{"refresh", "sometimes"}});
    invalid_offer({{"unknown", 1}});
    auto missing_limit = good;
    missing_limit["economy"]["shop"]["1"].erase("limit");
    reject([&] { economy::validate(missing_limit); }, "INVALID_REFRESH");
}

void mail() {
    Player p;
    p.rules["economy"] = {{"mailLimit", 2}, {"stackLimit", 5}};
    const Json plain = {{"title", "测试"}, {"content", ""}};
    Json reward = plain;
    reward["items"] = {{"1", 1}, {"2", 2}};
    reward["ttl"] = 50;
    p.act("mail.send", plain, true);
    auto& mailbox = p.state.at("mail");
    CHECK(mailbox.at(0).at("expiresAt") == p.now + 7 * 86400);
    CHECK(mailbox.at(0).at("sender") == "Server");
    p.denied("mail.claim", first, "MAIL_NO_ATTACHMENTS");
    p.act("mail.read", first);
    CHECK(mailbox.at(0).at("read") == true);
    p.act("mail.send", reward, true);
    p.denied("mail.send", plain, "MAILBOX_FULL", true);
    p.act("mail.delete", first);
    p.denied("mail.claim", first, "MAIL_NOT_FOUND");
    const Json second = {{"id", 2}};
    p.denied("mail.delete", second, "MAIL_UNCLAIMED");
    p.denied("mail.claim", {{"id", 2}, {"items", {{"9", 1}}}}, "INVALID_FIELDS");
    p.give({{"2", 4}});
    p.denied("mail.claim", second, "STACK_LIMIT");
    CHECK(mailbox.at(0).at("read") == false && mailbox.at(0).at("claimed") == false);
    p.take({{"2", 1}});
    --p.now;
    p.denied("mail.claim", second, "CLOCK_ROLLBACK");
    p.now = 149;
    Player corrupt = p;
    corrupt.state.at("mail").push_back(mailbox.at(0));
    corrupt.denied("mail.claim", second, "INVALID_MAILBOX");
    p.act("mail.claim", second);
    CHECK(mailbox.at(0).at("read") == true && mailbox.at(0).at("claimed") == true);
    CHECK(p.state.at("inventory") == Json({{"1", 1}, {"2", 5}}));
    Player resumed = p;
    resumed.state = Json::parse(p.state.dump());
    resumed.denied("mail.claim", second, "MAIL_ALREADY_CLAIMED");
    p.act("mail.delete", second);
    CHECK(mailbox.empty());

    p.act("mail.send", reward, true);
    CHECK(mailbox.at(0).at("id") == 3);
    p.now += 50;
    p.denied("mail.claim", {{"id", 3}}, "MAIL_EXPIRED");
    p.act("mail.delete", {{"id", 3}});
    p.act("mail.send", reward, true);
    p.act("mail.send", plain, true);
    p.now += 50;
    p.act("mail.send", plain, true);
    CHECK(mailbox.size() == 2 && mailbox.at(0).at("id") == 5 && mailbox.at(1).at("id") == 6);

    for (const Json& patch : Json::array({{{"ttl", 0}}, {{"ttl", UINT64_MAX}}, {{"title", " "}},
         {{"sender", "a\nb"}}, {{"title", std::string(101, 'a')}}, {{"items", {{"1", 6}}}}})) {
        auto invalid = plain;
        invalid.update(patch);
        p.denied("mail.send", invalid, "", true);
    }
    p.state["lastMailId"] = INT32_MAX;
    p.denied("mail.send", plain, "MAIL_ID_EXHAUSTED", true);
    p.now = INT64_MAX;
    p.denied("mail.send", plain, "INVALID_TIME", true);
}

void trading() {
    Player p;
    p.rules = example();
    p.denied("shop.buy", first, "INSUFFICIENT_ITEMS");
    p.denied("shop.buy", {{"id", 1}, {"cost", Json::object()}}, "INVALID_FIELDS");
    p.denied("craft", {{"id", 1}, {"items", {{"5", 100}}}}, "INVALID_FIELDS");
    for (const auto& count : Json::array({0, -1, true, 1.0, 10001, UINT64_MAX})) {
        p.denied("shop.buy", {{"id", 1}, {"count", count}}, "");
    }
    p.act("daily.claim", Json::object());
    p.denied("daily.claim", Json::object(), "DAILY_ALREADY_CLAIMED");
    p.give({{"43", 99}});
    const Json two = {{"id", 1}, {"count", 2}};
    p.denied("shop.buy", two, "STACK_LIMIT");
    p.take({{"43", 99}});
    p.act("shop.buy", two);
    p.denied("shop.buy", first, "LIMIT_REACHED");
    p.act("craft", first);
    CHECK(p.state.at("inventory") == Json({{"44", 1}}));
    CHECK(!p.state.contains("recipes"));
    p.rules["economy"]["recipes"]["1"]["limit"] = 1;
    p.give({{"43", 4}});
    p.act("craft", first);
    p.denied("craft", first, "LIMIT_REACHED");
    CHECK(p.state.at("shop").at("1").at("count") == 2);
    CHECK(p.state.at("recipes").at("1").at("count") == 1);
    p.now += 86400 * 30;
    p.denied("craft", first, "LIMIT_REACHED");

    Player overlap;
    overlap.rules["economy"]["recipes"]["1"] = {
        {"cost", {{"1", INT32_MAX}}}, {"items", {{"1", INT32_MAX}, {"2", 1}}}
    };
    economy::validate(overlap.rules);
    overlap.give({{"1", INT32_MAX}});
    overlap.denied("craft", two, "INSUFFICIENT_ITEMS");
    overlap.act("craft", first);
    CHECK(overlap.state.at("inventory") == Json({{"1", INT32_MAX}, {"2", 1}}));
    overlap.rules["economy"]["recipes"]["1"]["cost"] = {{"1", 1}};
    overlap.denied("craft", {{"id", 1}, {"count", 10000}}, "STACK_LIMIT");
}

void capacity() {
    // Exhaustively compare a small two-item exchange against its arithmetic model.
    for (int slots : {1, 2}) {
        for (int balance = 1; balance <= 6; ++balance) {
            for (int count = 1; count <= 4; ++count) {
                Player p;
                p.rules["economy"] = {{"slots", slots}, {"stackLimit", 6}};
                p.rules["economy"]["shop"]["1"] = {
                    {"cost", {{"1", 2}}}, {"items", {{"2", 3}}}, {"limit", 4}
                };
                economy::validate(p.rules);
                p.give({{"1", balance}});
                const Json args = {{"id", 1}, {"count", count}};
                const int left = balance - 2 * count;
                if (left < 0) p.denied("shop.buy", args, "INSUFFICIENT_ITEMS");
                else if (3 * count > 6) p.denied("shop.buy", args, "STACK_LIMIT");
                else if (left > 0 && slots == 1) p.denied("shop.buy", args, "INVENTORY_FULL");
                else {
                    p.act("shop.buy", args);
                    Json expected = {{"2", 3 * count}};
                    if (left > 0) expected["1"] = left;
                    CHECK(p.state.at("inventory") == expected);
                    CHECK(p.state.at("shop").at("1").at("count") == count);
                }
            }
        }
    }
}

void refresh() {
    using namespace std::chrono;
    // 2024-04-01 is both Monday and the first of the month.
    const auto boundary = (sys_days{2024y / April / 1} - 4h).time_since_epoch() / 1s;
    for (auto refresh : {"daily", "weekly", "monthly"}) {
        Player p;
        p.rules = example();
        auto& offer = p.rules["economy"]["shop"]["1"];
        offer["refresh"] = refresh;
        offer["limit"] = 1;
        economy::validate(p.rules);
        p.now = boundary - 1;
        p.act("daily.claim", Json::object());
        p.act("shop.buy", first);
        p.denied("shop.buy", first, "LIMIT_REACHED");
        p.now = boundary;
        p.act("shop.buy", first);
        p.give({{"42", 95}});
        p.denied("daily.claim", Json::object(), "STACK_LIMIT");
        p.take({{"42", 1}});
        p.act("daily.claim", Json::object());
        --p.now;
        p.denied("daily.claim", Json::object(), "DAILY_ALREADY_CLAIMED");
        p.denied("shop.buy", first, "CLOCK_ROLLBACK");
        const std::string_view interval = refresh;
        const int length = interval == "daily" ? 1 : interval == "weekly" ? 7 : 30;
        p.now += length * 86400;
        p.denied("shop.buy", first, "LIMIT_REACHED");
        ++p.now;
        p.act("shop.buy", first);
    }
}

} // namespace

int main() {
    defaults_and_authority();
    usable_items();
    validate_rules();
    mail();
    trading();
    capacity();
    refresh();
}
