#include "packet_fixture.hpp"
#include "../src/protocol/draws.hpp"

#include <barrier>
#include <future>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"draws.json"});
    // Make the wish immediate to assert exact protocol rewards deterministically.
    rules["draws"]["schedules"]["931"]["guarantee"] = 1;
    PacketFixture<> f(rules);
    constexpr auto info = "GetGachaInfoReq", open = "GachaOpenWishNotify", wish = "GachaWishReq",
                   pull = "DoGachaReq";
    const Json page{{"gacha_type", 93}, {"gacha_schedule_id", 931}};
    auto card = page;
    card["item_id"] = 9302;
    auto query = page;
    query["gacha_times"] = 3;
    query["gacha_random"] = 3;
    const auto initial = f.send(info, empty, false);
    const auto& album = initial.at("gacha_info_list").front();
    require(initial.at("gacha_random") == 1 && album.at("is_new_wish") && album.at("is_wish_item_enabled"));
    require(album.at("schedule_id") == 931 && album.at("gacha_type") == 93);
    require(album.at("left_gacha_times") == 3 && album.at("wish_item_id_list").size() == 3);
    require(!album.contains("cost_item_id") && !album.contains("gacha_record_url"));
    f.denied(wish, card, "DRAW_WISH_CLOSED");
    require(f.send(open, page) == page);
    f.denied(open, page, "DRAW_ALREADY_OPEN");
    const auto selected = f.send(wish, card);
    require(selected.at("wish_item_id") == 9302 && selected.at("wish_max_progress") == 1);
    const auto ready = f.send(info, empty, false);
    require(ready.at("gacha_random") == 3 && !ready.at("gacha_info_list").front().value("is_new_wish", false));
    f.denied(wish, card, "DRAW_WISH_UNCHANGED");
    auto invalid = query;
    invalid["gacha_tag"] = "untrusted";
    f.denied(pull, invalid, "INVALID_FIELDS");
    invalid = query;
    invalid["gacha_random"] = UINT32_MAX;
    f.denied(pull, invalid, "OUT_OF_RANGE");
    const Json member{{"message_id", f.registry.id(pull).value()}};
    f.denied("UnionCmdNotify", {{"cmd_list", {member}}}, "INVALID_BATCH_MEMBER");

    const auto saved = f.players.get(f.uid);
    const Json args{{"type", 93}, {"scheduleId", 931}, {"count", 3}, {"sequence", 3}};
    auto restricted = [&](auto fn) {
        try {
            fn();
            require(false);
        } catch (const domain::Error& error) {
            require(string_view(error.what()) == "SINGLE_ACTION_REQUIRED");
        }
        const auto current = f.players.get(f.uid);
        require(current.version == saved.version && current.state == saved.state);
    };
    restricted([&] {
        domain::Players::Transaction tx(f.players, f.uid, saved.version);
        tx.apply("draws.pull", args);
        tx.preview();
    });
    restricted([&] { f.players.execute_many(f.uid, "draws.pull", Json::array({args}), saved.version); });

    const auto result = f.send(pull, query);
    require(result.at("new_gacha_random") == 4 && result.at("daily_gacha_times") == 3);
    require(result.value("left_gacha_times", 0) == 0 && result.at("cur_schedule_daily_gacha_times") == 3);
    require(result.at("wish_item_id") == 9302 && result.at("gacha_times") == 3);
    const auto& prizes = result.at("gacha_item_list");
    require(prizes.size() == 3 && prizes.front().at("is_gacha_item_new"));
    const auto& first = prizes.front().at("token_item_list").front();
    require(first.at("item_id") == 109 && first.at("count") == 2);
    for (const auto& prize : prizes) require(prize.at("gacha_item").at("item_id") == 9302);
    for (int i : {1, 2}) {
        const auto& extra = prizes.at(i).at("transfer_items").front().at("item");
        require(!prizes.at(i).value("is_gacha_item_new", false) && extra.at("item_id") == 109 && extra.at("count") == 1);
    }
    const auto committed = f.players.get(f.uid);
    require(committed.state.at("inventory") == Json({{"109", 4}}));
    require(committed.state.at("draws").at("history").size() == 3);
    f.denied(pull, query, "DRAW_STALE");
    require(f.send(wish, page).value("wish_item_id", 0) == 0);

    // A fresh album without a wish uses real server randomness. Both requests
    // present the same public sequence and database revision. Only one caller
    // may receive a result, and the response must match the committed ledger.
    f.uid = f.db.create_account("collector", "another test password", 43).uid;
    query["gacha_random"] = 1;
    query["gacha_times"] = 1;
    const auto revision = f.players.get(f.uid).version;
    const auto frame = f.frame(pull, query);
    std::barrier start(2);
    auto attempt = [&]() -> Json {
        start.arrive_and_wait();
        try {
            const auto reply = f.dispatcher.dispatch(f.uid, frame, revision);
            require(reply.revision == revision + 1);
            return f.registry.decode("DoGachaRsp", reply.frame.body);
        } catch (const storage::Conflict&) {
            return empty;
        }
    };
    auto other = std::async(std::launch::async, attempt);
    const auto a = attempt(), b = other.get();
    require(a.empty() != b.empty());
    const auto& success = a.empty() ? b : a;
    const auto after = f.players.get(f.uid);
    require(after.version == revision + 1 && after.state.at("inventory") == Json({{"109", 2}}));
    const auto& history = after.state.at("draws").at("history");
    require(history.size() == 1 && success.at("gacha_item_list").front().at("gacha_item").at("item_id") ==
            history.front().at("itemId"));
    f.denied(pull, query, "DRAW_STALE");
    require(f.tested.size() == protocol::handlers::draws_requests.size());
    for (auto name : protocol::handlers::draws_requests) require(f.tested.contains(name));
}
