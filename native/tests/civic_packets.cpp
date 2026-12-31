#include "../src/protocol/civic.hpp"
#include "packet_fixture.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"world.json", "scenes.json", "civic.json"}));
    const Json city{{"city_id", 1}}, offer{{"offering_id", 1}}, partial{{"scene_id", 1}, {"area_id", 1}, {"item_num", 1}};
    const Json stage{{"offering_id", 1}, {"level", 1}}, level{{"city_id", 1}, {"level", 1}};
    const Json explore{{"city_id", 1}, {"explore_id_list", {1}}};
    const Json quests{{"city_id", 1}, {"parent_quest_list", {1, 2}}};
    const auto info = [&] { return f.send("GetCityReputationInfoReq", city, false).at("city_reputation_info"); };
    const auto map = [&] { return f.send("GetCityReputationMapInfoReq", empty, false).at("reward_info_list"); };
    require(!info().at("explore_info").value("is_open", false));
    f.denied("GetCityReputationInfoReq", {{"city_id", 99}}, "UNKNOWN_CIVIC_CITY");
    f.denied("PlayerOfferingReq", offer, "WRONG_SCENE");
    f.denied("TakeCityReputationLevelRewardReq", level, "SCENE_NOT_VISITED");
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    require(info().at("explore_info").at("explore_percent") == 25);
    f.denied("PlayerOfferingReq", offer, "INSUFFICIENT_ITEMS");
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 5}}}});
    f.denied("LevelupCityReq", {{"scene_id", 2}, {"area_id", 1}, {"item_num", 1}}, "WRONG_SCENE");
    require(f.send("LevelupCityReq", partial).at("city_info") == Json{{"city_id", 1}, {"crystal_num", 1}});
    f.denied("LevelupCityReq", {{"scene_id", 1}, {"area_id", 1}, {"item_num", 2}}, "CIVIC_OVERPAY");
    f.denied("TakeOfferingLevelRewardReq", stage, "REWARD_NOT_READY");
    require(f.send("PlayerOfferingReq", offer).at("offering_data").at("level") == 1);
    require(f.players.get(f.uid).state.at("inventory").at("101") == 3);
    const auto overview = map();
    require(overview.front().at("type") == "_CityReputationRewardType_REPUTATION_REWARD_LEVEL");
    require(overview.front().at("EHJFGNGHIKB") == Json::array({1}));
    const auto receipt = f.send("TakeOfferingLevelRewardReq", stage);
    require(receipt.at("take_level") == 1 && receipt.at("offering_id") == 1);
    require(receipt.at("item_list") == Json::array({{{"item_id", 102}, {"count", 1}}}));
    f.denied("TakeOfferingLevelRewardReq", stage, "REWARD_ALREADY_CLAIMED");
    require(f.send("TakeCityReputationLevelRewardReq", level).at("item_list").front().at("item_id") == 109);
    require(map().front().at("FPOEMNAPIOK") == Json::array({1}));
    require(f.send("PlayerOfferingReq", offer).at("offering_data").at("taken_level_reward_list") == Json::array({1}));
    f.denied("PlayerOfferingReq", offer, "PREREQUISITE_NOT_MET");
    f.denied("TakeCityReputationExploreRewardReq", explore, "REWARD_NOT_READY");
    f.players.execute(f.uid, "scene.interact", {{"entityId", 11}});
    require(info().at("explore_info").at("explore_percent") == 50);
    f.denied("TakeCityReputationExploreRewardReq", {{"city_id", 1}, {"explore_id_list", {1, 2}}}, "REWARD_NOT_READY");
    require(f.send("TakeCityReputationExploreRewardReq", explore).at("item_list").front().at("item_id") == 103);
    require(info().at("explore_info").at("taken_explore_reward_list") == Json::array({1}));
    require(info().at("level") == 2 && info().at("exp") == 30);

    const auto complete = [&](int id) {
        f.players.execute(f.uid, "quest.accept", {{"questId", id}});
        f.players.administer(f.uid, "quest.progress", {{"questId", id}, {"progress", 2}});
    };
    complete(1);
    require(info().at("quest_info").at("EOIKEGGKCNB") == Json::array({1}));
    f.denied("TakeCityReputationParentQuestReq", quests, "REWARD_NOT_READY");
    f.denied("TakeCityReputationParentQuestReq", {{"city_id", 1}, {"parent_quest_list", {1, 1}}}, "DUPLICATE_ID");
    complete(2);
    const auto items = f.send("TakeCityReputationParentQuestReq", quests).at("item_list");
    require(items == Json::array({{{"item_id", 102}, {"count", 2}}, {{"item_id", 104}, {"count", 1}}}));
    require(info().at("quest_info").at("ALNNJOJMNCF") == Json::array({1, 2}));
    require(info().at("exp") == 50);
    f.denied("TakeCityReputationParentQuestReq", quests, "REWARD_ALREADY_CLAIMED");
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 4}}}});
    require(f.send("PlayerOfferingReq", offer).at("offering_data").at("is_new_max_level") == true);
    f.denied("PlayerOfferingReq", offer, "CIVIC_COMPLETE");
    require(info().at("level") == 3 && info().at("exp") == 75);
    require(f.tested.size() == protocol::handlers::civic_requests.size());
    for (auto name : protocol::handlers::civic_requests) require(f.tested.contains(name));
}
