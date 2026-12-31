#include "example_rules.hpp"
#include <io/xiaohua/domain/draws.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace draws = domain::draws;

namespace {
constexpr auto open_album = "draws.open", select_card = "draws.wish", collect = "draws.pull";
const Json page{{"scheduleId", 931}, {"type", 93}};
Json wish(int card) {
    auto args = page;
    args["itemId"] = card;
    return args;
}
Json pull(int sequence, int count = 1) {
    auto args = page;
    args["sequence"] = sequence;
    args["count"] = count;
    return args;
}

template<class Fn>
void denied(string_view expected, Fn&& fn) {
    try {
        fn();
    } catch (const domain::Error& error) {
        if (error.what() == expected) return;
        throw;
    }
    throw std::runtime_error("Expected " + std::string(expected));
}
} // namespace

int main() {
    const auto original = examples({"draws.json"});
    auto rules = original;
    draws::validate(rules);
    draws::validate(empty);
    require(draws::catalog(empty).empty() && draws::catalog(rules) == rules.at("draws"));
    auto invalid = [&](auto edit, string_view code) {
        auto bad = original;
        edit(bad.at("draws").at("schedules").at("931"));
        denied(code, [&] { draws::validate(bad); });
    };
    invalid([](Json& p) { p["cost"] = {{"101", 1}}; }, "INVALID_FIELDS");
    invalid([](Json& p) { p["duplicate"] = empty; }, "INVALID_ITEMS");
    invalid([](Json& p) { p["cards"]["9301"]["weight"] = 0; }, "OUT_OF_RANGE");
    invalid([](Json& p) { p["cards"]["9301"]["weight"] = 0.2; }, "INVALID_NUMBER");
    invalid([](Json& p) { p["dailyLimit"] = 4; }, "OUT_OF_RANGE");
    invalid([](Json& p) { p["guarantee"] = 0; }, "OUT_OF_RANGE");
    invalid([](Json& p) { p["endsAt"] = 1; }, "INVALID_TIME");
    invalid([](Json& p) { p["cards"] = empty; }, "INVALID_CARDS");

    const Json initial{{"inventory", empty}, {"profile", {{"level", 8}}}};
    auto state = initial;
    auto run = [&](string_view action, const Json& args, std::int64_t now, bool admin = false) {
        require(draws::apply(state, action, args, rules, now, admin));
    };
    auto reject = [&](string_view action, const Json& args, std::int64_t now, string_view code) {
        const auto saved = state;
        denied(code, [&] { run(action, args, now); });
        require(state == saved);
    };
    require(!draws::apply(state, "daily.claim", empty, empty, 1, false));
    denied("DRAWS_DISABLED", [&] { draws::snapshot(state, empty, 1); });
    denied("PLAYER_ONLY", [&] { run(collect, pull(1), 1, true); });
    const auto overview = draws::snapshot(state, rules, 1);
    require(overview.at("sequence") == 1 && overview.at("available").at("931").at("left") == 3);
    require(draws::snapshot(state, rules, 0).at("available").empty());
    require(draws::snapshot(state, rules, 4102444800LL).at("available").empty());
    require(state == initial);
    reject(collect, pull(1), 0, "DRAW_CLOSED");
    reject(collect, pull(1), 4102444800LL, "DRAW_CLOSED");
    reject(collect, pull(1, 0), 1, "OUT_OF_RANGE");
    reject(collect, pull(1, 11), 1, "OUT_OF_RANGE");
    reject(collect, pull(1, 4), 1, "LIMIT_REACHED");
    reject(collect, pull(2), 1, "DRAW_STALE");
    auto fake = pull(1);
    fake["type"] = 92;
    reject(collect, fake, 1, "UNKNOWN_SCHEDULE");
    fake["itemId"] = 9301;
    reject(collect, fake, 1, "INVALID_FIELDS");
    reject(select_card, wish(9301), 1, "DRAW_WISH_CLOSED");
    run(open_album, page, 1);
    reject(open_album, page, 1, "DRAW_ALREADY_OPEN");
    reject(select_card, wish(9), 1, "UNKNOWN_CARD");
    run(select_card, wish(9301), 1);
    reject(select_card, wish(9301), 1, "DRAW_WISH_UNCHANGED");
    reject(collect, pull(1), 1, "DRAW_STALE");
    run(collect, pull(3, 3), 71999);
    const auto& log = state.at("draws").at("history");
    require(log.size() == 3);
    int count = 0, paid = 0;
    for (const auto& entry : log) {
        require(entry.at("sequence") == 3 && entry.at("at") == 71999);
        count += entry.at("itemId") == 9301;
        paid += entry.at("isNew").get<bool>() ? 2 : 1;
    }
    require(count >= 1 && state.at("inventory").at("109") == paid && state.at("profile") == initial.at("profile"));
    reject(collect, pull(4), 71999, "LIMIT_REACHED");
    reject(collect, pull(3), 72000, "DRAW_STALE");
    state = Json::parse(state.dump());
    const auto before = state;
    const auto morning = draws::snapshot(state, rules, 72000);
    require(morning.at("daily") == 0 && morning.at("available").at("931").at("wishId") == 9301);
    require(before == state);
    // Force the boundary of a pity cycle independently of the earlier random selections.
    state["draws"]["albums"]["931"]["progress"] = 2;
    run(collect, pull(4), 72000);
    const auto prize = state.at("draws").at("history").back();
    require(prize.at("itemId") == 9301 && prize.at("guaranteed") && !prize.at("isNew").get<bool>());
    require(state.at("inventory").at("109") == paid + 1);
    reject(collect, pull(5), 71999, "CLOCK_ROLLBACK");
    state["draws"]["albums"]["931"]["progress"] = 2;
    run(select_card, wish(9302), 72000);
    require(state.at("draws").at("albums").at("931").at("progress") == 0);
    run(select_card, wish(0), 72000);
    require(state.at("draws").at("albums").at("931").at("wishId") == 0);
    rules["draws"]["schedules"]["931"]["guarantee"] = 1;
    reject(collect, pull(7), 72000, "DRAW_RULES_CHANGED");
    require(draws::snapshot(state, rules, 72000).at("available").empty());

    state = initial;
    rules = original;
    rules["economy"] = {{"slots", 1}, {"stackLimit", 10}};
    state["inventory"] = {{"101", 1}};
    reject(collect, pull(1), 1, "INVENTORY_FULL");
    state["inventory"] = {{"109", 9}};
    reject(collect, pull(1), 1, "STACK_LIMIT");
    state["inventory"] = {{"109", 5}};
    reject(collect, pull(1, 3), 1, "STACK_LIMIT");

    rules = original;
    auto another = rules.at("draws").at("schedules").at("931");
    another["type"] = 94;
    another["dailyLimit"] = 1;
    rules["draws"]["schedules"]["941"] = another;
    draws::validate(rules);
    state = initial;
    const Json other{{"scheduleId", 941}, {"type", 94}, {"count", 1}, {"sequence", 1}};
    run(collect, other, 1);
    const auto limits = draws::snapshot(state, rules, 1).at("available");
    require(limits.at("941").at("left") == 0 && limits.at("931").at("left") == 2);
    reject(collect, pull(2, 3), 1, "LIMIT_REACHED");
    run(collect, pull(2, 2), 1);
    for (int day = 1; day <= 17; ++day) run(collect, pull(day + 2, 3), day * 86400);
    const auto& history = state.at("draws").at("history");
    require(history.size() == 50 && history.back().at("sequence") == 19 && history.back().at("slot") == 3);
    const auto& album = state.at("draws").at("albums").at("931");
    std::int64_t collected = 0;
    for (const auto& n : album.at("owned")) collected += domain::positive(n);
    require(collected == 53 && album.at("total") == 53);
}
