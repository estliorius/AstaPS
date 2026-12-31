#include <io/xiaohua/domain/compounds.hpp>
#include <io/xiaohua/domain/production.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location loc = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Compound check failed at line " + std::to_string(loc.line()));
}

struct Fixture {
    Json rules, state = {{"profile", {{"level", 1}}}, {"inventory", {{"201", 100}}}};
    std::int64_t now = 100;

    Fixture() {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/production.json");
        rules = Json::parse(file);
        production::validate(rules);
    }
    void act(std::string_view action, const Json& args) {
        require(production::apply(state, action, args, rules, now, false));
    }
    void reject(std::string_view action, const Json& args, std::string_view code,
                std::source_location loc = std::source_location::current()) {
        const auto before = state;
        try {
            act(action, args);
        } catch (const Error& e) {
            require(e.what() == code && before == state, loc);
            return;
        }
        require(false, loc);
    }
};

void append_and_claim() {
    Fixture f;
    const Json one{{"id", 31}, {"count", 1}};
    const Json claim{{"id", 31}};
    f.reject("compound.start", {{"id", 33}, {"count", 1}}, "COMPOUND_LOCKED");
    f.reject("compound.start", {{"id", 31}, {"count", 0}}, "OUT_OF_RANGE");
    f.reject("compound.start", {{"id", 34}, {"count", 1}}, "UNKNOWN_COMPOUND");
    f.act("compound.start", {{"id", 31}, {"count", 3}});
    f.now = 99;
    f.reject("compound.start", one, "CLOCK_ROLLBACK");
    f.now = 109;
    f.reject("compound.claim", claim, "COMPOUND_NOT_READY");
    f.now = 115;
    f.act("compound.start", one);
    f.reject("compound.start", {{"id", 31}, {"count", 2}}, "COMPOUND_QUEUE_FULL");
    auto orders = compounds::orders(f.state, f.now);
    require(orders.at(0) == Json({{"id", 31}, {"outputCount", 1}, {"waitCount", 3}, {"outputTime", 120}}));
    f.act("compound.claim", claim);
    require(f.state.at("inventory").at("202") == 1);
    f.now = 119;
    f.reject("compound.claim", claim, "COMPOUND_NOT_READY");
    f.now = 120;
    f.act("compound.claim", claim);
    require(f.state.at("inventory").at("202") == 2);
    f.now = 1000;
    f.act("compound.start", one);
    orders = compounds::orders(f.state, f.now);
    require(orders.at(0).at("outputCount") == 2 && orders.at(0).at("outputTime") == 1010);
    f.act("compound.claim", claim);
    f.now = 1009;
    f.reject("compound.claim", claim, "COMPOUND_NOT_READY");
    f.now = 1010;
    f.act("compound.claim", claim);
    require(f.state.at("inventory") == Json({{"201", 90}, {"202", 5}}));
    require(compounds::orders(f.state, f.now).empty());
}

void frozen_and_atomic() {
    Fixture f;
    f.state["profile"]["level"] = 3;
    for (int id : {31, 32, 33}) f.act("compound.start", {{"id", id}, {"count", 2}});
    auto& recipes = f.rules["production"]["compounds"];
    recipes["31"]["items"]["202"] = 7;
    f.reject("compound.start", {{"id", 31}, {"count", 1}}, "COMPOUND_RECIPE_CHANGED");
    recipes.clear();
    f.now = 160;
    const Json all{{"all", true}};
    const Json group{{"groupId", 1}};
    f.reject("compound.claim", {{"groupId", 3}}, "COMPOUND_NOT_READY");
    f.reject("compound.claim", {{"all", false}}, "INVALID_COMPOUND_TARGET");
    f.reject("compound.claim", {{"all", true}, {"id", 31}}, "INVALID_COMPOUND_TARGET");
    f.rules["economy"]["slots"] = 2;
    f.reject("compound.claim", all, "INVENTORY_FULL");
    require(compounds::rewards(f.state, group, f.now) == Json({{"202", 6}}));
    f.act("compound.claim", group);
    f.reject("compound.claim", group, "COMPOUND_NOT_READY");
    require(f.state.at("compounds").size() == 1);
    f.rules["economy"]["slots"] = 3;
    f.act("compound.claim", all);
    require(f.state.at("inventory") == Json({{"201", 88}, {"202", 6}, {"203", 2}}));
    f.reject("compound.claim", all, "COMPOUND_NOT_READY");
}

void limits() {
    Fixture f;
    const Json order{{"id", 31}, {"count", 2}};
    f.now = 253402300798;
    f.reject("compound.start", order, "INVALID_TIME");
    f.now = 100;
    auto& recipe = f.rules["production"]["compounds"]["31"];
    recipe["items"]["202"] = INT32_MAX;
    f.reject("compound.start", order, "STACK_LIMIT");
    recipe["items"]["202"] = 1;
    f.state["inventory"].clear();
    f.reject("compound.start", order, "INSUFFICIENT_ITEMS");
    recipe["maxCount"] = 0;
    try {
        production::validate(f.rules);
        require(false);
    } catch (const Error& error) {
        require(std::string_view(error.what()) == "OUT_OF_RANGE");
    }
}
} // namespace

int main() {
    append_and_claim();
    frozen_and_atomic();
    limits();
}
