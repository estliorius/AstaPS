#include "../src/protocol/supplies.hpp"
#include "packet_fixture.hpp"

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
using domain::Json;
using Fixture = PacketFixture<>;

Json rules() {
    auto merged = examples({"onboarding.json", "supplies.json"});
    // Keep checks independent of wall-clock test duration.
    merged["supplies"]["meals"]["106"]["cooldownSeconds"] = 3600;
    return merged;
}

void cooking(Fixture& f) {
    const Json ask{{"recipe_id", 1}}, cook{{"recipe_id", 1}, {"cook_count", 1}, {"assist_avatar", 7}};
    f.denied("PlayerCookArgsReq", ask, "EMPTY_ROSTER");
    f.players.execute(f.uid, "onboarding.start", {{"avatarId", 7}});
    f.denied("PlayerCookArgsReq", {{"recipe_id", 1}, {"assist_avatar", 8}}, "AVATAR_NOT_OWNED");
    f.denied("PlayerCookArgsReq", {{"recipe_id", 2}}, "COOK_RECIPE_LOCKED");
    f.denied("PlayerCookReq", {{"recipe_id", 1}, {"cook_count", 1}, {"qte_quality", 2}}, "COOK_QUALITY_MISMATCH");
    f.denied("PlayerCookReq", {{"recipe_id", 1}, {"cook_count", 2}}, "COOK_MASTERY_REQUIRED");
    f.denied("PlayerCookReq", {{"recipe_id", 1}, {"cook_count", 1}, {"GFLBGMPGCIE", 9}}, "INVALID_FIELDS");
    for (int i = 0; i < 2; ++i) {
        require(f.send("PlayerCookArgsReq", ask, false).at("qte_range_ratio") == 1.0 + 0.5 * i);
        auto result = f.send("PlayerCookReq", cook);
        require(result.at("recipe_data") == Json{{"recipe_id", 1}, {"proficiency", i + 1}});
        require(result.at("qte_quality") == 1 && !result.contains("extral_item_list"));
        require(result.at("item_list").front() == Json{{"item_id", 106}, {"count", 1}});
    }
    require(f.send("PlayerCookArgsReq", ask, false).at("qte_range_ratio") == 2);
    auto result = f.send("PlayerCookReq", {{"recipe_id", 1}, {"cook_count", 2}, {"qte_quality", 2}});
    require(result.at("item_list").front() == Json{{"item_id", 106}, {"count", 2}});
    require(result.at("extral_item_list") == result.at("item_list") && result.at("qte_quality") == 2);
    require(f.players.get(f.uid).state.at("inventory") == Json{{"106", 6}});
    f.denied("PlayerCookReq", cook, "INSUFFICIENT_ITEMS");
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 1}, {"102", 1}}}});
    require(f.send("PlayerCookReq", {{"recipe_id", 2}, {"cook_count", 1}}).at("item_list").front().at("item_id") == 107);
}

void shortcuts(Fixture& f) {
    const Json quick{{"client_sequence", 123}}, bag{{"material_id", 106}};
    const Json list{{"_material_id_list", {106, 107}}, {"_current_slot_num", 2}};
    const Json box{{"lunch_box_data", {{"slot_material_map", {{"1", 106}, {"2", 107}}}}}};
    Json select{{"material_id", 106}, {"tag_list", {"WidgetSlotTag_WIDGET_SLOT_QUICK_USE"}}};
    require(f.send("GetWidgetSlotReq", empty, false).empty());
    f.denied("QuickUseWidgetReq", quick, "SUPPLY_SLOT_EMPTY");
    f.denied("WidgetDoBagReq", {{"material_id", 103}}, "UNKNOWN_MEAL");
    f.denied("_SetWidgetQuickSlotListReq", {{"_material_id_list", {106, 106}}}, "INVALID_SUPPLY_SLOTS");
    f.denied("SetWidgetSlotReq", {{"material_id", 106}, {"tag_list", {"WidgetSlotTag_WIDGET_SLOT_ATTACH_AVATAR"}}},
             "INVALID_SUPPLY_SLOTS");
    f.denied("SetUpLunchBoxWidgetReq", {{"lunch_box_data", {{"slot_material_map", {{"2", 106}}}}}},
             "INVALID_SUPPLY_SLOTS");
    require(f.send("_SetWidgetQuickSlotListReq", list) == list);
    require(f.send("_GetWidgetQuickSlotListReq", empty, false) == list);
    require(f.send("GetWidgetSlotReq", empty, false).at("slot_list").front().at("material_id") == 107);
    require(f.send("SetWidgetSlotReq", select) == select);
    select["op"] = "WidgetSlotOp_DETACH";
    require(f.send("SetWidgetSlotReq", select) == select);
    require(f.send("_GetWidgetQuickSlotListReq", empty, false).at("_material_id_list") == Json::array({107}));
    require(f.send("SetUpLunchBoxWidgetReq", box) == box);
    f.denied("QuickUseWidgetReq", {{"_is_force_ignore_cd", true}}, "INVALID_FIELDS");
    require(f.send("QuickUseWidgetReq", quick) == Json{{"client_sequence", 123}, {"material_id", 106}});
    const auto slot = f.send("GetWidgetSlotReq", empty, false).at("slot_list").front();
    const auto after = f.players.get(f.uid);
    require(slot.at("is_active") == true && slot.at("cd_over_time") == after.state.at("supplies").at("nextUseAt"));
    require(after.state.at("inventory") == Json{{"106", 5}, {"107", 1}, {"103", 1}});
    f.denied("WidgetDoBagReq", bag, "SUPPLY_COOLDOWN");
    require(f.send("_SetWidgetQuickSlotListReq", empty).empty());
    f.uid = f.db.create_account("cook", "test password", 43).uid;
    f.players.execute(f.uid, "onboarding.start", {{"avatarId", 8}});
    f.denied("PlayerCookArgsReq", {{"recipe_id", 2}}, "COOK_RECIPE_LOCKED");
    f.denied("SetUpLunchBoxWidgetReq", box, "INSUFFICIENT_ITEMS");
    f.players.administer(f.uid, "inventory.give", {{"items", {{"106", 1}}}});
    require(f.send("WidgetDoBagReq", bag) == bag);
    require(f.players.get(f.uid).state.at("inventory") == Json{{"102", 2}, {"103", 1}});
}
} // namespace

int main() {
    Fixture f(rules());
    cooking(f);
    shortcuts(f);
    require(f.tested.size() == protocol::handlers::supplies_requests.size());
    for (auto name : protocol::handlers::supplies_requests) require(f.tested.contains(name));
}
