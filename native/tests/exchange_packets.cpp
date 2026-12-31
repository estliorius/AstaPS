#include "packet_fixture.hpp"
#include "../src/protocol/exchange.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"exchange.json"}));
    {
        PacketFixture<> campaign(examples({"workshop.json"}));
        auto& players = campaign.players;
        const auto id = campaign.uid;
        players.administer(id, "inventory.give", {{"items", {{"101", 6}}}});
        const Json purchase{{"version", 1}, {"goodsId", 911}, {"count", 2}, {"purchased", 0}};
        players.execute(id, "exchange.buy", purchase);
        const auto progress = players.get(id).state.at("seasons").at("1").at("tasks").at("5").at("progress");
        require(progress == 2);
        players.execute(id, "season.task", {{"seasonId", 1}, {"taskId", 5}});
        require(players.get(id).state.at("seasons").at("1").at("score") == 5);
    }
    constexpr auto index = "GetShopmallDataReq", sheets = "GetActivityShopSheetInfoReq",
                   brief = "ReunionBriefInfoReq", refill = "BuyResinReq";
    const Json shops = Json::array({91});
    require(f.send(index, empty, false).at("shop_type_list") == shops);
    const auto one = f.send(index, {{"request_type", 1}, {"param", 91}}, false);
    require(one.at("param") == 91 && one.at("shop_type_list") == shops);
    f.denied(index, {{"request_type", 2}}, "OUT_OF_RANGE");
    f.denied(index, {{"param", 91}}, "INVALID_FIELDS");
    f.denied(sheets, {{"shop_type", UINT32_MAX}}, "OUT_OF_RANGE");
    f.denied(sheets, {{"shop_type", 92}}, "UNKNOWN_SHOP");
    const auto list = f.send(sheets, {{"shop_type", 91}}, false);
    require(list.at("shop_type") == 91 && list.at("sheet_info_list").size() == 2);
    const auto& page = list.at("sheet_info_list").front();
    require(page.at("sheet_id") == 901 && page.at("begin_time") == 1 && page.at("end_time") == 4102444800LL);
    require(!f.send(brief, empty, false).value("is_activate", false));
    require(!f.players.get(f.uid).state.contains("exchange"));
    f.denied(refill, empty, "INSUFFICIENT_ITEMS");

    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 10}}}});
    const auto initial = f.players.get(f.uid);
    const Json order{{"version", 1}, {"goodsId", 911}, {"count", 2}, {"purchased", 0}};
    domain::Players::Transaction tx(f.players, f.uid, initial.version);
    tx.apply("exchange.buy", order);
    require(tx.preview().state.at("inventory").at("109") == 2);
    try {
        f.players.execute_many(f.uid, "exchange.buy", Json::array({order, order}), initial.version);
        require(false);
    } catch (const domain::Error& error) {
        require(string_view(error.what()) == "EXCHANGE_STALE");
    }
    const Json topup{{"message_id", f.registry.id(refill).value()}};
    f.denied("UnionCmdNotify", {{"cmd_list", {topup, topup}}}, "LIMIT_REACHED");
    require(f.players.get(f.uid).state == initial.state && f.players.get(f.uid).version == initial.version);
    require(f.send(refill).at("cur_value") == 6);
    require(f.players.get(f.uid).state.at("inventory").at("101") == 8);
    f.denied(refill, empty, "LIMIT_REACHED");

    // Advance the inactivity gap without delaying the packet suite.
    f.db.update_player(f.uid, [](Json& state) {
        auto& record = state.at("exchange");
        const auto before = record.at("lastAt").get<std::int64_t>() - 259201;
        record["lastAt"] = before;
        record["recoveredAt"] = before;
        record["daily"]["period"] = domain::number(record.at("daily").at("period")) - 3;
    });
    require(!f.send(brief, empty, false).value("is_activate", false));
    const auto purchase = f.players.execute(f.uid, "exchange.buy", order);
    const auto& task = purchase.state.at("exchange").at("returning");
    const auto active = f.send(brief, empty, false);
    const auto& info = active.at("reunion_brief_info");
    require(active.at("is_activate") && info.at("version") == "1" && info.at("mission_id") == 91);
    require(info.at("start_time") == task.at("startAt") && info.at("finish_time") == task.at("endsAt"));
    const Json claim{{"missionId", 91}, {"startAt", info.at("start_time")}};
    f.players.execute(f.uid, "exchange.claim", claim);
    require(f.players.get(f.uid).state.at("inventory").at("110") == 1);
    require(!f.send(brief, empty, false).value("is_activate", false));
    require(f.tested.size() == protocol::handlers::exchange_requests.size());
    for (auto name : protocol::handlers::exchange_requests) require(f.tested.contains(name));
}
