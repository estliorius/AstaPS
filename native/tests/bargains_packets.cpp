#include "packet_fixture.hpp"
#include "../src/protocol/bargains.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"scenes.json", "devices.json", "bargains.json"}));
    constexpr auto list = "GetAllActivatedBargainDataReq";
    constexpr auto detail = "GetBargainDataReq";
    constexpr auto offer = "BargainOfferPriceReq";
    const Json query{{"bargain_id", 81}}, low{{"bargain_id", 81}, {"price", 1}},
               pay{{"bargain_id", 81}, {"price", 9}};
    const auto uid = f.uid;
    auto setup = [&] {
        f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
        f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 12}}}});
        f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    };
    require(f.players.catalog().at("bargains").dump().find("reserve") == std::string::npos);
    require(f.send(list, empty, false).empty());
    f.denied(detail, query, "WRONG_SCENE");
    f.denied(offer, low, "WRONG_SCENE");
    setup();
    f.denied(detail, {{"bargain_id", 9999}}, "UNKNOWN_BARGAIN");
    f.denied(detail, {{"bargain_id", 82}}, "BARGAIN_LOCKED");
    f.denied(offer, {{"bargain_id", 81}, {"price", UINT32_MAX}}, "OUT_OF_RANGE");
    const auto initial = f.send(list, empty, false).at("snapshot_list");
    require(initial.size() == 1 && initial.front().at("expected_price") == 7);
    require(initial.front().at("cur_mood") == 100 && !initial.front().contains("lowest_price"));
    const auto one = f.send(detail, query, false);
    require(one.at("bargain_id") == 81 && one.at("snapshot") == initial.front());
    const auto before = f.players.get(uid);
    const auto counter = f.send(offer, low);
    require(counter.at("bargain_result") == "BargainResultType_BARGAIN_SINGLE_FAIL");
    require(counter.at("result_param") == 6 && counter.at("cur_mood") == 66);
    require(f.players.get(uid).state.at("inventory") == before.state.at("inventory"));
    const auto quote = f.send(detail, query, false).at("snapshot");
    require(quote.at("expected_price") == 6 && quote.at("cur_mood") == 66 && !quote.contains("lowest_price"));
    f.denied(offer, low, "BARGAIN_RAISE_REQUIRED");
    f.uid = f.db.create_account("merchant", "another test password", 43).uid;
    setup();
    require(f.send(detail, query, false) == one);
    f.send(offer, low);
    f.send(offer, {{"bargain_id", 81}, {"price", 2}});
    const auto failed = f.send(offer, {{"bargain_id", 81}, {"price", 3}});
    require(failed.at("bargain_result") == "BargainResultType_BARGAIN_COMPLETE_FAIL");
    require(failed.at("result_param") == 15 && failed.value("cur_mood", 0) == 0);
    f.denied(offer, pay, "BARGAIN_COOLDOWN");
    require(f.send(list, empty, false).empty());
    f.uid = uid;
    const auto completed = f.send(offer, pay);
    require(completed.value("bargain_result", "BargainResultType_BARGAIN_COMPLETE_SUCC") ==
            "BargainResultType_BARGAIN_COMPLETE_SUCC");
    require(completed.at("result_param") == 6 && completed.at("cur_mood") == 66);
    const auto saved = f.players.get(uid);
    require(saved.state.at("inventory") == Json({{"101", 6}, {"42", 3}, {"102", 2}}));
    require(saved.state.dump().find("reserve") == std::string::npos);
    f.denied(offer, pay, "BARGAIN_COMPLETED");
    f.denied(detail, query, "BARGAIN_COMPLETED");
    require(f.send(list, empty, false).empty());
    require(f.tested.size() == protocol::handlers::bargains_requests.size());
    for (auto name : protocol::handlers::bargains_requests) require(f.tested.contains(name));
}
