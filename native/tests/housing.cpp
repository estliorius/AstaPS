#include <io/xiaohua/domain/housing.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Housing assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(std::string_view code, F&& action, std::source_location at = std::source_location::current()) {
    try {
        action();
    } catch (const Error& error) {
        if (code == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json sample() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/housing.json");
    require(file.good());
    auto rules = Json::parse(file);
    housing::validate(rules);
    return rules;
}

const Json empty = Json::object();
const Json stool{{"furnitureId", 801}};
const Json order{{"furnitureId", 801}, {"slotId", 1}};
const Json slot{{"slotId", 1}};
const Json layout = Json::parse(R"({"placements":[{"furnitureId":801,"x":1,"z":2,"rotation":90}]})");

struct Player {
    Json rules = sample();
    Json state = {{"inventory", {{"42", 5}}}};
    std::int64_t now = 100;
    void run(std::string_view action, const Json& args = empty) {
        require(housing::apply(state, action, args, rules, now, false));
    }
    void denied(std::string_view code, std::string_view action, const Json& args = empty,
                std::source_location at = std::source_location::current()) {
        auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(state == before, at);
    }
};

void validation() {
    housing::validate(empty);
    require(housing::catalog(empty) == empty);
    Player p;
    require(!housing::apply(p.state, "craft", empty, p.rules, 0, false));
    require(housing::catalog(p.rules) == p.rules.at("housing"));
    auto invalid = [&](const char* path, const Json& value, std::string_view code) {
        auto rules = p.rules;
        rules[Json::json_pointer(std::string("/housing") + path)] = value;
        reject(code, [&] { housing::validate(rules); });
    };
    invalid("/gridSize", 129, "OUT_OF_RANGE");
    invalid("/workstations", 0, "OUT_OF_RANGE");
    invalid("/intervalSeconds", 0, "OUT_OF_RANGE");
    invalid("/coinLimit", UINT64_MAX, "INVALID_NUMBER");
    invalid("/furniture/801/seconds", 1.25, "INVALID_NUMBER");
    invalid("/furniture/801/cost/42", 0, "OUT_OF_RANGE");
    invalid("/furniture/801/coins", 10001, "OUT_OF_RANGE");
    invalid("/levels/2/comfort", 2, "INVALID_HOME_LEVELS");
    invalid("/levels/2/rewards", empty, "INVALID_ITEMS");
    invalid("/levels/4", empty, "INVALID_HOME_LEVELS");
}

void workstations() {
    Player p;
    p.denied("HOME_REQUIRED", "home.make", stool);
    p.run("home.enter");
    p.denied("INVALID_FIELDS", "home.make", {{"furnitureId", 801}, {"cost", empty}});
    p.denied("AVATAR_NOT_OWNED", "home.make", {{"furnitureId", 801}, {"avatarId", 4}});
    p.state["world"]["avatars"]["4"] = empty;
    p.run("home.make", {{"furnitureId", 801}, {"avatarId", 4}});
    p.denied("HOME_AVATAR_BUSY", "home.make", {{"furnitureId", 801}, {"avatarId", 4}});
    p.run("home.make", {{"furnitureId", 802}});
    p.denied("HOME_WORKSTATIONS_FULL", "home.make", stool);
    p.denied("UNKNOWN_FURNITURE_JOB", "home.cancel", {{"slotId", 1}, {"furnitureId", 802}});
    p.rules["housing"]["furniture"]["802"]["cost"]["42"] = 5;
    p.now = 104;
    p.run("home.cancel", {{"slotId", 2}, {"furnitureId", 802}});
    require(p.state.at("inventory").at("42") == 4);
    p.denied("FURNITURE_NOT_READY", "home.take", order);
    p.state = Json::parse(p.state.dump());
    p.rules["housing"]["furniture"]["801"]["seconds"] = 99;
    p.now = 105;
    p.denied("FURNITURE_COMPLETE", "home.cancel", order);
    p.run("home.take", order);
    require(p.state.at("housing").at("furniture").at("801") == 1);
    p.denied("UNKNOWN_FURNITURE_JOB", "home.take", order);
    p.now = 103;
    p.denied("CLOCK_ROLLBACK", "home.enter");
    p.now = 253402300799;
    p.denied("INVALID_TIME", "home.make", stool);
}

void editing() {
    Player p;
    p.run("home.enter");
    p.run("home.make", stool);
    p.now = 105;
    p.run("home.take", order);
    p.denied("HOME_EDIT_REQUIRED", "home.arrange", layout);
    p.run("home.edit", {{"enabled", true}});
    p.denied("HOME_EDIT_REQUIRED", "home.arrange", layout);
    p.run("home.editReady");
    p.denied("INVALID_EDIT_MODE", "home.editReady");
    auto bad = layout;
    bad["placements"][0]["rotation"] = 45;
    p.denied("INVALID_ROTATION", "home.arrange", bad);
    bad = layout;
    bad["placements"][0]["x"] = 12;
    p.denied("OUT_OF_RANGE", "home.arrange", bad);
    bad = layout;
    bad["placements"].push_back(layout.at("placements").front());
    p.denied("HOME_TILE_OCCUPIED", "home.arrange", bad);
    bad["placements"][1]["x"] = 2;
    p.denied("FURNITURE_NOT_OWNED", "home.arrange", bad);
    p.run("home.arrange", layout);
    p.run("home.blueprint.save", slot);
    p.denied("BLUEPRINT_OCCUPIED", "home.blueprint.save", slot);
    p.run("home.arrange", {{"placements", Json::array()}});
    p.rules["housing"]["gridSize"] = 1;
    p.denied("OUT_OF_RANGE", "home.blueprint.apply", slot);
    p.rules["housing"]["gridSize"] = 12;
    p.run("home.blueprint.apply", slot);
    p.run("home.blueprint.delete", slot);
    p.denied("UNKNOWN_BLUEPRINT", "home.blueprint.apply", slot);
    p.now = 500;
    p.denied("HOME_EDIT_ACTIVE", "home.collect");
    p.denied("HOME_LEVEL_REQUIRED", "home.reward", {{"level", 1}});
    p.run("home.edit", {{"enabled", false}});
    p.run("home.reward", {{"level", 1}});
    p.denied("REWARD_ALREADY_CLAIMED", "home.reward", {{"level", 1}});
    p.now = 529;
    p.denied("NO_HOME_COINS", "home.collect");
    p.now = 530;
    p.run("home.collect");
    require(p.state.at("inventory").at("810") == 1);
    p.denied("NO_HOME_COINS", "home.collect");
    p.now = 253402300799;
    p.rules["economy"]["stackLimit"] = 60;
    p.denied("STACK_LIMIT", "home.collect");
    p.state["inventory"].erase("810");
    p.run("home.collect");
    require(p.state.at("inventory").at("810") == 60);
}
} // namespace

int main() {
    validation();
    workstations();
    editing();
}
