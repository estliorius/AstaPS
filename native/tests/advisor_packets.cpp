#include "packet_fixture.hpp"
#include "../src/protocol/advisor.hpp"
#include <io/xiaohua/domain/advisor.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"gear.json", "training.json", "combat.json"}));
    constexpr auto info = "GetGameplayRecommendationReq", wear = "WearTpsEquipReq";
    const Json weapon{{"type", 1}, {"avatar_id", 7}, {"WeaponRequest", empty}};
    const Json skill{{"type", 2}, {"avatar_id", 7}, {"SkillRequest", {{"skill_depot_id", 7}}}};
    const Json confirm{{"avatar_guid", "7"}, {"equip_guid_list", {"1", "3"}}};
    f.denied(info, weapon, "AVATAR_NOT_OWNED");
    for (int avatar : {7, 8}) f.players.administer(f.uid, "avatar.grant", {{"avatarId", avatar}});
    f.denied(info, weapon, "NO_RECOMMENDATION");
    f.denied(info, skill, "NO_RECOMMENDATION");
    auto unsupported = skill;
    unsupported["SkillRequest"]["skill_depot_id"] = 8;
    f.denied(info, unsupported, "ADVISOR_SKILL_SOURCE");
    unsupported["type"] = 3;
    f.denied(info, unsupported, "ADVISOR_UNSUPPORTED");

    f.players.administer(f.uid, "inventory.give", {{"items", {{"501", 3}, {"503", 1}}}});
    for (int item : {501, 502, 503}) f.players.administer(f.uid, "equipment.grant", {{"itemId", item}});
    f.players.execute(f.uid, "equipment.equip", {{"id", 2}, {"avatarId", 8}});
    const auto before = f.players.get(f.uid);
    const auto suggestions = f.send(info, weapon, false);
    require(suggestions.at("type") == 1 && suggestions.at("avatar_id") == 7);
    const auto& weapons = suggestions.at("WeaponResponse").at("weapon_list");
    require(weapons.size() == 1 && weapons.front().at("_use_weapon_id") == 501);
    require(weapons.front().at("source") == "_GameplayRecommendationWeaponSourceType_IN_BAG");
    require(!weapons.front().contains("_usage_rate"));
    const auto skill_options = f.send(info, skill, false).at("SkillResponse");
    require(skill_options.at("skill_depot_id") == 7 && skill_options.at("skill_id_list") == Json::array({701}));
    const auto advice = domain::advisor::recommend(before.state, f.players.catalog(), 7);
    require(advice.at("ids") == Json::array({1, 3}) && advice.at("skills").front().at("ready"));
    require(f.players.get(f.uid).state == before.state);
    f.denied(wear, {{"avatar_guid", "7"}, {"equip_guid_list", {"2", "3"}}}, "ADVISOR_STALE");
    f.denied(wear, {{"avatar_guid", "7"}, {"equip_guid_list", {"1", "1"}}}, "DUPLICATE_ID");
    f.denied(wear, {{"avatar_guid", "7"}, {"equip_guid_list", {"1", "999999999999"}}}, "INVALID_ID");
    f.players.execute(f.uid, "equipment.lock", {{"id", 3}, {"locked", true}});
    f.denied(wear, confirm, "ADVISOR_STALE");
    f.players.execute(f.uid, "equipment.lock", {{"id", 3}, {"locked", false}});
    try {
        f.dispatcher.dispatch(f.uid, f.frame(wear, confirm), before.version);
        require(false);
    } catch (const storage::Conflict&) {}
    require(f.send(wear, confirm) == confirm);
    f.denied(wear, confirm, "ADVISOR_UNCHANGED");
    const auto worn = f.players.get(f.uid);
    require(worn.state.at("inventory") == before.state.at("inventory"));
    const auto& items = worn.state.at("equipment").at("items");
    require(items.at("1").at("avatarId") == 7 && items.at("2").at("avatarId") == 8 && items.at("3").at("avatarId") == 7);

    const auto started = f.players.execute(f.uid, "combat.start", {{"avatarId", 7}, {"encounterId", 1}});
    const auto& participant = started.state.at("combat").at("active").at("members").front();
    for (auto field : {"maxHp", "attack", "defense", "gear"})
        require(participant.at(field) == advice.at("projected").at(field));
    f.denied(wear, confirm, "BATTLE_IN_PROGRESS");
    require(f.tested.size() == protocol::handlers::advisor_requests.size());
    for (auto name : protocol::handlers::advisor_requests) require(f.tested.contains(name));
}
