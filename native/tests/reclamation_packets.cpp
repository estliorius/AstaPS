#include "packet_fixture.hpp"
#include "../src/protocol/reclamation.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"gear.json", "reclamation.json"}));
    constexpr auto offer = "GetReliquaryOfferingReq", buy = "GetReliquaryPurchaseReq",
                   transfer = "GetReliquaryTransferReq", dust = "GetReliquaryDustReq",
                   select = "GetReliquaryDustSelectReq", recommend = "GetReliquaryRecommendationReq";
    const auto uid = f.uid;
    f.players.administer(uid, "avatar.grant", {{"avatarId", 7}});
    f.players.administer(uid, "inventory.give", {{"items", {{"101", 24}}}});
    const Json material{{"schedule_id", 91}, {"item_list", Json::array({Json{{"item_id", 101}, {"count", 3}}})}};
    const Json recipe{{"schedule_id", 91}, {"config_id", 601}, {"reliquary_type", 3},
                      {"main_prop_type", 81}, {"append_prop_type_list", Json::array({82})}};
    const Json convert{{"guid_list", Json::array({"1"})}}, proposal{{"guid", "1"}, {"append_prop_type_list", Json::array({83})}};
    const Json avatar{{"avatar_id", 7}}, accept{{"guid", "1"}, {"is_use_new", true}};
    f.denied(recommend, avatar, "NO_RECOMMENDATION");
    f.denied(buy, recipe, "INSUFFICIENT_CREDIT");
    auto bad = material;
    bad["item_list"].push_back(material.at("item_list").front());
    f.denied(offer, bad, "DUPLICATE_ID");
    bad = material;
    bad["item_list"][0]["count"] = 1;
    f.denied(offer, bad, "EQUIPMENT_COST_MISMATCH");
    require(f.send(offer, material) == material);
    bad = recipe;
    bad["schedule_id"] = 95;
    f.denied(buy, bad, "RECLAMATION_SCHEDULE");
    bad = recipe;
    bad["append_prop_type_list"] = Json::array({81});
    f.denied(buy, bad, "INVALID_RECLAMATION_PROPS");
    const Json receipt{{"schedule_id", 91}, {"config_id", 601}};
    require(f.send(buy, recipe) == receipt);
    f.denied(transfer, {{"guid_list", Json::array({"18446744073709551615"})}}, "INVALID_ID");
    f.denied(transfer, {{"guid_list", Json::array({"1", "1"})}}, "DUPLICATE_ID");
    f.denied(recommend, {{"avatar_id", 7}, {"element_type", 1}}, "UNSUPPORTED_RECOMMENDATION_ELEMENT");
    f.denied(recommend, {{"avatar_id", 8}}, "AVATAR_NOT_OWNED");
    const auto selected = f.send(recommend, avatar, false);
    const auto row = selected.at("reliquary_list").front();
    require(selected.at("avatar_id") == 7 && row.at("equip_type") == 3);
    require(row.at("main_prop_data_list").front() == Json({{"main_prop_id", 81}, {"permillage", 1000}}));
    f.players.execute(uid, "presets.save", {{"avatarId", 7}, {"index", 1}, {"name", "watch"}, {"ids", Json::array({1})}});
    f.denied(transfer, convert, "EQUIPMENT_REFERENCED");
    f.denied("ReliquaryDecomposeReq", convert, "EQUIPMENT_REFERENCED");
    f.players.execute(uid, "presets.delete", {{"avatarId", 7}, {"index", 1}});
    require(f.send(dust, proposal).at("guid") == "1");
    f.denied(transfer, convert, "RECLAMATION_PENDING");
    f.denied("ReliquaryDecomposeReq", convert, "RECLAMATION_PENDING");
    f.denied(select, {{"guid", "2"}}, "RECLAMATION_NOT_PENDING");
    require(f.send(select, {{"guid", "1"}}).empty());
    require(f.players.get(uid).state.at("reclamation").at("items").at("1").at("append") == Json::array({82}));
    require(f.send(dust, proposal).at("guid") == "1");
    require(f.send(select, accept).empty());
    require(f.players.get(uid).state.at("reclamation").at("items").at("1").at("append") == Json::array({83}));
    f.denied(select, accept, "RECLAMATION_NOT_PENDING");
    f.uid = f.db.create_account("other", "another test password", 43).uid;
    f.denied(transfer, convert, "EQUIPMENT_NOT_FOUND");
    f.uid = uid;
    const auto first = f.send(transfer, convert);
    require(first.at("add_exp") == 2 && first.at("remain_exp") == 2);
    require(first.at("transfer_item_list").front() == Json({{"item_id", 102}, {"count", 2}}));
    f.denied(transfer, convert, "EQUIPMENT_NOT_FOUND");
    for (int n = 0; n < 2; ++n) {
        require(f.send(offer, material) == material);
        require(f.send(buy, recipe) == receipt);
    }
    const Json exchange{{"schedule_id", 91}, {"reliquary_guid_list", Json::array({"2"})}};
    require(f.send(offer, exchange) == exchange);
    require(f.players.get(uid).state.at("reclamation").at("credit") == 2);
    const auto second = f.send(transfer, {{"guid_list", Json::array({"3"})}});
    require(second.at("old_exp") == 2 && second.at("add_exp") == 2 && second.value("remain_exp", 0) == 0);
    require(second.at("transfer_item_list").size() == 2);
    const auto state = f.players.get(uid).state;
    require(state.at("equipment").at("items").empty() && state.at("reclamation").at("items").empty());
    require(state.at("inventory") == Json({{"101", 10}, {"102", 4}, {"109", 1}}));
    require(f.tested.size() == protocol::handlers::reclamation_requests.size());
    for (auto name : protocol::handlers::reclamation_requests) require(f.tested.contains(name));
}
