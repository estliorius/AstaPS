#include "example_rules.hpp"
#include <io/xiaohua/domain/advisor.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/training.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace advisor = domain::advisor;

namespace {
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

void same_stats(const Json& state, const Json& plan) {
    const auto actual = domain::combat::party_member(state, 7, 7);
    for (auto field : {"maxHp", "attack", "defense", "gear"}) {
        require(actual.at(field) == plan.at("projected").at(field));
        require(domain::number(plan.at("current").at(field)) + plan.at("delta").at(field).get<int>() ==
                actual.at(field).get<int>());
    }
}
} // namespace

int main() {
    const auto rules = examples({"gear.json", "training.json", "combat.json"});
    const Json initial{{"inventory", {{"501", 2}, {"503", 1}}},
                       {"world", {{"avatars", {{"7", empty}, {"8", empty}}}}}};
    auto state = initial;
    const auto inspect = [&] { return advisor::recommend(state, rules, 7); };
    const auto equip = [&](string_view action, const Json& args) {
        require(domain::equipment::apply(state, action, args, rules, 10, action == "equipment.grant"));
    };
    const auto wear = [&](const Json& ids) {
        require(advisor::apply(state, "advisor.wear", {{"avatarId", 7}, {"ids", ids}}, rules, 15, false));
    };
    const auto reject = [&](const Json& ids, string_view code) {
        const auto saved = state;
        denied(code, [&] { wear(ids); });
        require(saved == state);
    };
    require(!advisor::apply(state, "gear.refine", empty, rules, 0, false));
    denied("AVATAR_NOT_OWNED", [&] { advisor::recommend(state, rules, 99); });
    const auto blank = inspect();
    require(blank.at("ids").empty() && blank.at("reason") == "NO_RECOMMENDATION" && state == initial);
    require(blank.at("skills").front().at("attackGain") == 1 && blank.at("talent").at("hpGain") == 6);
    require(blank.at("talent").at("defenseGain") == 1 && blank.at("talent").at("ready"));
    require(advisor::recommend(state, empty, 8).at("skills").empty());
    reject({1}, "NO_RECOMMENDATION");
    for (int id : {501, 502, 503}) equip("equipment.grant", {{"itemId", id}});
    equip("equipment.equip", {{"id", 1}, {"avatarId", 8}});
    equip("equipment.equip", {{"id", 2}, {"avatarId", 7}});
    const auto demo = state;
    const auto plan = inspect();
    require(state == demo && plan.at("ids") == Json::array({2, 3}) && plan.at("weapons").empty());
    require(plan.at("canWear") && plan.at("delta").at("attack") == 1 && plan.at("delta").at("defense") == 1);
    require(advisor::recommend(state, rules, 8).at("weapons") == Json::array({501}));
    reject({1, 3}, "ADVISOR_STALE");
    reject({2}, "ADVISOR_STALE");
    reject({2, 2}, "DUPLICATE_ID");
    reject({2, 3.0}, "INVALID_NUMBER");
    reject(empty, "INVALID_BATCH");
    state["field"]["active"] = empty;
    require(inspect().at("reason") == "BATTLE_IN_PROGRESS");
    reject({2, 3}, "BATTLE_IN_PROGRESS");
    state = demo;
    state["hazards"]["active"] = empty;
    reject({2, 3}, "WATER_ACTIVE");
    state = demo;
    equip("equipment.lock", {{"id", 3}, {"locked", true}});
    require(inspect().at("ids") == Json::array({2}));
    reject({2, 3}, "ADVISOR_STALE");
    state = demo;
    state["gear"]["items"]["3"] = {{"favorite", true}};
    reject({2, 3}, "ADVISOR_STALE");
    state = demo;
    state["reclamation"]["pending"] = {{"id", 3}};
    reject({2, 3}, "ADVISOR_STALE");
    state = demo;
    wear({3, 2});
    same_stats(state, plan);
    require(state.at("equipment").at("items").at("1").at("avatarId") == 8);
    require(state.at("inventory") == initial.at("inventory") && state.at("world") == initial.at("world"));
    require(inspect().at("reason") == "ADVISOR_UNCHANGED");
    reject({2, 3}, "ADVISOR_UNCHANGED");

    domain::training::apply(state, "avatar.skill", {{"avatarId", 7}, {"skillId", 701}, {"oldLevel", 1}}, rules, false);
    auto skill = inspect().at("skills").front();
    require(skill.at("reason") == "TRAINING_REQUIREMENTS" && skill.at("oldLevel") == 2);
    state["world"]["avatars"]["7"].update({{"level", 3}, {"promoteLevel", 1}});
    require(inspect().at("skills").front().at("reason") == "INSUFFICIENT_ITEMS");
    state["inventory"] = {{"501", 3}, {"502", 1}};
    require(inspect().at("skills").front().at("ready"));
    state["world"]["avatars"]["7"]["skillLevelMap"]["702"] = 33;
    require(inspect().at("skills").front().at("reason") == "ADVISOR_CAP");

    // Ranks on a different slot have reached both combat caps. The level-two
    // copy wins even though the level-one copy has better individual ranks.
    state = initial;
    for (int id : {501, 501, 503}) equip("equipment.grant", {{"itemId", id}});
    state["equipment"]["items"]["2"]["level"] = 2;
    for (auto id : {"1", "3"}) state["gear"]["items"][id] = {{"promotion", 16}, {"refinement", 16}};
    const auto ranked = inspect();
    require(ranked.at("ids") == Json::array({2, 3}) && ranked.at("projected").at("promotion") == 16);
    const auto candidates = state;
    wear(ranked.at("ids"));
    same_stats(state, ranked);
    state = candidates;
    equip("equipment.equip", {{"id", 1}, {"avatarId", 7}});
    equip("equipment.lock", {{"id", 1}, {"locked", true}});
    const auto pinned = inspect();
    require(pinned.at("ids") == Json::array({1, 3}) && pinned.at("changes").front().at("locked"));
    wear(pinned.at("ids"));
    require(state.at("equipment").at("items").at("1").at("locked"));
    same_stats(state, pinned);

    // Equal combat outcomes keep the equipped copy, then prefer a stable ID.
    state = candidates;
    state["equipment"]["items"]["2"]["level"] = 1;
    require(inspect().at("ids") == Json::array({1, 3}));
    equip("equipment.equip", {{"id", 2}, {"avatarId", 7}});
    require(inspect().at("ids") == Json::array({2, 3}));
    state["equipment"]["items"]["2"]["slot"] = 7;
    denied("EQUIPMENT_SLOT_CHANGED", [&] { inspect(); });
}
