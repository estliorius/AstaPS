#include "example_rules.hpp"
#include <io/xiaohua/domain/players.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

namespace {
const Json start{{"fieldId", 1}, {"avatarId", 7}};
const Json bolt{{"skill", "bolt"}}, dash{{"skill", "dash"}}, guard{{"skill", "guard"}};
const Json bind{{"abilities", {1, 3, 5, 6}}};
Json sample() { return examples({"scenes.json", "field.json"}); }
Json face(int x, int z, const char* mode = "enter") { return {{"mode", mode}, {"forward", {x, 0, z}}}; }
Json receipt(int id, int x, std::string_view phase) {
    return {{"projectileId", id}, {"phase", phase}, {"position", {x, 0, 0}}};
}

struct Battle {
    domain::Rules rules;
    Json state{{"profile", {{"level", 1}}}, {"world", {{"avatars", {{"7", empty}}}}}, {"inventory", empty}};
    explicit Battle(Json data = sample()) : rules(std::move(data)) {
        act(0, "scene.enter", {{"sceneId", 1}});
        act(0, "field.start", start);
    }
    const Json& run() const { return state.at("field").at("active"); }
    const Json& last() const { return state.at("field").at("last"); }
    void act(int time, string_view name, const Json& input = empty) {
        auto next = state;
        rules.apply(next, name, input, 1000 + time, false);
        state.swap(next);
    }
    void denied(int time, string_view name, const Json& args, string_view expected,
                std::source_location location = std::source_location::current()) {
        const auto original = state;
        try { act(time, name, args); }
        catch (const domain::Error& error) {
            if (expected != error.what())
                throw std::runtime_error("At line " + std::to_string(location.line()) + " received " + error.what());
            require(state == original, location);
            return;
        }
        require(false, location);
    }
};

void loadout() {
    Battle battle;
    const Json cast{{"sequence", 1}, {"abilityId", 3}};
    battle.denied(0, "field.invoke", cast, "ABILITIES_NOT_BOUND");
    battle.denied(0, "field.change", bind, "ABILITIES_NOT_BOUND");
    battle.denied(0, "field.prepare", {{"abilities", {1, 1}}}, "DUPLICATE_ABILITY");
    battle.denied(0, "field.prepare", {{"abilities", {1, 2, 3, 4, 5}}}, "INVALID_LOADOUT");
    battle.act(0, "field.prepare", bind);
    battle.denied(0, "field.prepare", bind, "ABILITIES_ALREADY_BOUND");
    battle.denied(0, "field.skill", {{"skill", "burst"}}, "ABILITY_NOT_EQUIPPED");
    battle.denied(0, "field.invoke", {{"sequence", 1}, {"abilityId", 6}, {"target", 111}}, "INVALID_FIELD_TARGET");
    battle.act(0, "field.invoke", cast);
    battle.denied(1, "field.invoke", cast, "INVALID_CAST_SEQUENCE");
    battle.denied(1, "field.change", bind, "REBIND_COOLDOWN");
    battle.denied(3, "field.change", bind, "UNCHANGED_ABILITIES");
    battle.act(3, "field.change", {{"abilities", {2, 3}}});
    require(battle.run().at("nextCast") == 2);
    battle.denied(3, "field.skill", guard, "FIELD_SKILL_COOLDOWN");
    battle.act(3, "field.invoke", {{"sequence", 2}, {"abilityId", 2}, {"target", 111}});
    require(battle.last().at("result") == "win");
}

void projectile() {
    Battle b;
    b.act(0, "field.lock", {{"target", 111}});
    b.act(0, "field.skill", bolt);
    require(b.run().at("enemies").front().at("hp") == 32);
    b.denied(0, "field.report", receipt(1, 1, "move"), "PROJECTILE_MISMATCH");
    b.act(1, "field.report", receipt(1, 1, "move"));
    require(b.run().at("projectile").at("remaining") == 5);
    b.denied(1, "field.report", receipt(1, 1, "move"), "PROJECTILE_ALREADY_REPORTED");
    auto hit = receipt(1, 2, "hit");
    hit["entityId"] = 112;
    b.denied(2, "field.report", hit, "PROJECTILE_MISMATCH");
    b.act(600, "field.tick");
    require(b.last().at("seconds") == 2 && b.last().at("lastProjectile").at("damage") == 32);
    const auto prior = b.state.at("inventory");
    hit["entityId"] = 111;
    b.act(601, "field.report", hit);
    b.denied(602, "field.report", hit, "PROJECTILE_ALREADY_REPORTED");
    b.act(603, "field.report", receipt(1, 2, "stop"));
    require(prior == b.state.at("inventory") && prior == Json{{"101", 1}, {"102", 2}});
    b.act(604, "field.start", start);
    b.act(604, "field.skill", bolt);
    require(b.run().at("projectile").at("id") == 2);
    b.denied(604, "field.report", hit, "PROJECTILE_MISMATCH");
}

void terrain() {
    Battle b;
    b.denied(0, "field.skill", dash, "DIRECTION_REQUIRED");
    b.act(0, "field.focus", face(1, 1));
    b.denied(0, "field.skill", dash, "CARDINAL_DIRECTION_REQUIRED");
    b.act(0, "field.focus", face(1, 0, "update"));
    b.denied(0, "field.skill", dash, "INVALID_FIELD_STEP");
    b.act(0, "field.focus", face(-1, 0, "update"));
    b.denied(0, "field.skill", dash, "INVALID_FIELD_STEP");
    b.act(0, "field.skill", bolt);
    b.act(2, "field.tick");
    const auto& blocked = b.run().at("lastProjectile");
    require(blocked.at("outcome") == "blocked" && blocked.at("position") == Json::array({-1, 0, 0}));
    b.act(2, "field.focus", face(0, 1, "update"));
    b.act(2, "field.skill", dash);
    require(b.run().at("position") == Json::array({0, 0, 2}));
    b.denied(2, "field.move", {{"position", {0, 0, 3}}}, "FIELD_MOVE_COOLDOWN");
    b.denied(3, "field.skill", dash, "FIELD_SKILL_COOLDOWN");

    auto rules = sample();
    rules["field"]["1"]["radius"] = 7;
    Battle expires(rules);
    expires.act(0, "field.focus", face(0, 1));
    expires.act(0, "field.skill", bolt);
    expires.denied(4, "field.skill", bolt, "PROJECTILE_IN_FLIGHT");
    expires.act(6, "field.tick");
    require(expires.run().at("lastProjectile").at("outcome") == "expired");

    // A pursuer moving onto a shot in the same tick is hit exactly once.
    rules["field"]["1"]["enemies"][0]["moveEvery"] = 1;
    Battle intercept(rules);
    intercept.act(0, "field.skill", bolt);
    intercept.act(1, "field.tick");
    require(intercept.last().at("seconds") == 1);
    require(intercept.last().at("lastProjectile").at("position") == Json::array({1, 0, 0}));
}
} // namespace

int main() {
    loadout();
    projectile();
    terrain();
}
