#include "example_rules.hpp"
#include <io/xiaohua/domain/exchange.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace market = domain::exchange;

namespace {
Json buy(int purchased, int count = 1, int id = 911) {
    return {{"goodsId", id}, {"count", count}, {"version", 1}, {"purchased", purchased}};
}

template<class Fn>
void denied(string_view code, Fn&& fn) {
    try {
        fn();
    } catch (const domain::Error& error) {
        if (error.what() == code) return;
        throw;
    }
    throw std::runtime_error("Expected " + std::string(code));
}
} // namespace

int main() {
    const auto original = examples({"exchange.json"});
    auto rules = original;
    market::validate(rules);
    market::validate(empty);
    require(market::catalog(empty).empty() && market::catalog(rules) == rules.at("exchange"));
    auto invalid = [&](auto edit, string_view code) {
        auto bad = original;
        edit(bad.at("exchange"));
        denied(code, [&] { market::validate(bad); });
    };
    invalid([](Json& c) { c["goods"]["911"]["sheetId"] = 999; }, "UNKNOWN_SHOP");
    invalid([](Json& c) { c["goods"]["911"]["items"] = {{"101", 9}}; }, "INVALID_EXCHANGE");
    invalid([](Json& c) { c["goods"]["911"]["energy"] = 0; }, "OUT_OF_RANGE");
    invalid([](Json& c) { c["goods"].erase("912"); }, "INVALID_EXCHANGE");
    invalid([](Json& c) { c["energy"]["seconds"] = 0; }, "OUT_OF_RANGE");
    invalid([](Json& c) { c["returning"]["idleSeconds"] = 1; }, "OUT_OF_RANGE");
    invalid([](Json& c) { c["shops"]["91"]["sheets"]["901"]["endsAt"] = 1; }, "INVALID_TIME");
    const Json initial{{"inventory", {{"101", 30}}}, {"profile", {{"level", 8}}}};
    auto state = initial;
    domain::Signals signals;
    require(!market::apply(state, "shop.buy", empty, empty, 0, false, signals));
    denied("EXCHANGE_DISABLED", [&] { market::sheets(state, empty, 0); });
    denied("UNKNOWN_SHOP", [&] { market::sheets(state, rules, 0, 9); });
    require(market::sheets(state, rules, 0).empty());
    require(market::sheets(state, rules, 1).at("91").size() == 2);
    require(market::sheets(state, rules, 4102444800LL).empty());
    require(market::mission(state, rules, 1).empty() && state == initial);
    auto run = [&](string_view name, const Json& args, std::int64_t now, bool admin = false) {
        require(market::apply(state, name, args, rules, now, admin, signals));
    };
    auto reject = [&](string_view name, const Json& args, std::int64_t now, string_view code) {
        const auto saved = state;
        const auto count = signals.size();
        denied(code, [&] { run(name, args, now); });
        require(state == saved && signals.size() == count);
    };
    constexpr auto order = "exchange.buy", refill = "exchange.refill", claim = "exchange.claim";
    const auto task = [](int start) { return Json{{"missionId", 91}, {"startAt", start}}; };
    reject(order, buy(0), 0, "EXCHANGE_CLOSED");
    reject(refill, empty, 0, "EXCHANGE_CLOSED");
    reject(order, buy(0, 0), 1, "OUT_OF_RANGE");
    reject(order, buy(0, 1, 913), 1, "UNKNOWN_OFFER");
    reject(order, buy(0, 3), 1, "EXCHANGE_ENERGY");
    reject(order, Json::array({buy(0)}), 1, "INVALID_FIELDS");
    auto altered = buy(0);
    altered["version"] = 2;
    reject(order, altered, 1, "EXCHANGE_STALE");
    altered["items"] = {{"110", 900}};
    reject(order, altered, 1, "INVALID_FIELDS");
    reject(refill, {{"energy", 2}}, 1, "INVALID_FIELDS");
    reject(claim, task(1), 1, "EXCHANGE_MISSION");

    run(order, buy(0, 2), 71999);
    require(state.at("inventory") == Json({{"101", 28}, {"109", 2}}));
    require(signals.size() == 1 && signals[0].id == 911 && signals[0].amount == 2 && signals[0].type == order);
    require(!state.at("exchange").contains("returning") && state.at("profile") == initial.at("profile"));
    reject(order, buy(0, 2), 71999, "EXCHANGE_STALE");
    run(refill, empty, 71999);
    reject(refill, empty, 71999, "LIMIT_REACHED");
    run(order, buy(2), 71999);
    reject(order, buy(3), 71999, "LIMIT_REACHED");
    run(order, buy(0, 1, 912), 71999);
    require(state.at("inventory").at("106") == 2 && state.at("exchange").at("energy") == 1);
    run(order, buy(3), 72000);
    require(state.at("exchange").at("daily").at("bought") == Json({{"911", 1}}));
    reject(refill, empty, 71999, "CLOCK_ROLLBACK");
    reject(order, buy(4), 72298, "EXCHANGE_ENERGY");
    run(order, buy(4), 72299);
    require(state.at("exchange").at("recoveredAt") == 72299);
    run(refill, empty, 72300);
    require(state.at("exchange").at("energy") == 4);
    reject(refill, empty, 172800, "EXCHANGE_FULL");
    run(order, buy(5), 172800);
    require(state.at("exchange").at("energy") == 5 && state.at("exchange").at("recoveredAt") == 172800);
    require(!state.at("exchange").contains("returning"));

    constexpr int back = 172800 + 259200;
    require(market::mission(state, rules, back).empty());
    reject(order, buy(5), back, "EXCHANGE_STALE");
    rules["economy"] = {{"slots", 3}, {"stackLimit", 4}};
    reject(order, buy(6), back, "STACK_LIMIT");
    rules = original;
    run(order, buy(6), back);
    require(market::mission(state, rules, back).at("count") == 1);
    reject(claim, task(back), back, "EXCHANGE_NOT_READY");
    run(order, buy(7), back + 1);
    state = Json::parse(state.dump());
    reject(claim, task(back - 1), back + 1, "EXCHANGE_MISSION");
    require(market::mission(state, rules, back + 86400).empty());
    reject(claim, task(back), back + 86400, "EXCHANGE_MISSION");
    rules["exchange"]["version"] = 2;
    reject(claim, task(back), back + 2, "EXCHANGE_MISSION");
    rules = original;
    rules["economy"] = {{"slots", 3}};
    reject(claim, task(back), back + 2, "INVENTORY_FULL");
    rules = original;
    run(claim, task(back), back + 2);
    require(state.at("inventory").at("110") == 1 && market::mission(state, rules, back + 2).empty());
    reject(claim, task(back), back + 2, "EXCHANGE_CLAIMED");
    run(order, buy(8, 2), back + 259202);
    reject(claim, task(back), back + 259202, "EXCHANGE_MISSION");
    run(claim, task(back + 259202), back + 259202);
    require(state.at("inventory").at("110") == 2);

    rules["exchange"]["goods"]["911"]["stock"] = 10;
    reject(order, buy(10), back + 259202, "EXCHANGE_SOLD_OUT");
    rules["exchange"]["goods"]["912"]["stock"] = 2;
    run(order, buy(1, 1, 912), back + 259202);
    reject(refill, empty, back + 259202, "EXCHANGE_SOLD_OUT");
    state = initial;
    const auto count = signals.size();
    run(order, buy(0), 12, true);
    require(signals.size() == count);
    state["inventory"] = empty;
    reject(refill, empty, 12, "INSUFFICIENT_ITEMS");
    reject(order, buy(1), 12, "INSUFFICIENT_ITEMS");
    rules = original;
    rules["exchange"]["version"] = 2;
    state = initial;
    run(refill, empty, 900000);
    require(!state.at("exchange").contains("returning"));
    rules = original;
    reject(order, buy(0), 900001, "EXCHANGE_STALE");
    rules = empty;
    reject(refill, empty, 900001, "EXCHANGE_DISABLED");
}
