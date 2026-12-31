#include "../src/protocol/housing.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Housing packet assertion failed at line " + std::to_string(at.line()));
}

Json settings() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/housing.json");
    require(file.good());
    auto rules = Json::parse(file);
    rules["housing"]["furniture"]["801"]["seconds"] = 3600;
    return rules;
}
} // namespace

int main() {
    protocol::Registry registry;
    storage::Repository db(":memory:");
    domain::Players players(db, settings());
    protocol::Dispatcher dispatcher(registry, players);
    const auto uid = db.create_account("designer", "test password", 42).uid;
    std::set<string_view> tested;
    auto frame = [&](string_view request, const Json& input) {
        return protocol::Frame{registry.id(request).value(), {}, registry.encode(request, input)};
    };
    auto denied = [&](string_view request, const Json& input, string_view code) {
        const auto before = players.get(uid);
        try {
            dispatcher.dispatch(uid, frame(request, input),
                                code == "REVISION_REQUIRED" ? std::nullopt : std::optional(before.version));
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            const auto after = players.get(uid);
            require(after.version == before.version && after.state == before.state);
            return;
        }
        throw std::runtime_error("Unexpected packet success");
    };
    auto send = [&](string_view request, const Json& input, bool write) {
        auto version = players.get(uid).version;
        if (write) denied(request, input, "REVISION_REQUIRED");
        auto reply = dispatcher.dispatch(uid, frame(request, input), write ? std::optional(version) : std::nullopt);
        const auto response = request == "GetFurnitureCurModuleArrangeCountReq" ? std::string("FurnitureCurModuleArrangeCountNotify")
            : std::string(request.substr(0, request.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode) == response);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        tested.insert(request);
        return registry.decode(response, reply.frame.body);
    };

    const auto empty = Json::object();
    const Json start{{"make_id", 801}};
    const Json job{{"make_id", 801}, {"index", 1}};
    const Json slot{{"slot_id", 1}};
    denied("TryEnterHomeReq", {{"target_uid", uid + 1}}, "UID_MISMATCH");
    denied("FurnitureMakeReq", empty, "HOME_REQUIRED");
    require(send("TryEnterHomeReq", empty, true).at("target_uid") == uid);
    denied("FurnitureMakeStartReq", start, "INSUFFICIENT_ITEMS");
    players.administer(uid, "inventory.give", {{"items", {{"42", 5}}}});
    denied("FurnitureMakeStartReq", {{"make_id", 801}, {"avatar_id", 5}}, "AVATAR_NOT_OWNED");
    auto queue = send("FurnitureMakeStartReq", start, true).at("furniture_make_slot");
    const auto& active = queue.at("furniture_make_data_list").front();
    require(active.at("make_id") == 801 && active.at("index") == 1 && active.at("dur_time") == 3600);
    require(send("FurnitureMakeReq", empty, false).at("furniture_make_slot") == queue);
    denied("TakeFurnitureMakeReq", job, "FURNITURE_NOT_READY");
    denied("TakeFurnitureMakeReq", {{"index", 1}, {"make_id", 801}, {"is_fast_finish", true}}, "INVALID_FIELDS");
    require(send("FurnitureMakeCancelReq", job, true).at("make_id") == 801);
    require(players.get(uid).state.at("inventory").at("42") == 5);
    send("FurnitureMakeStartReq", start, true);
    // Backdate the stored fixture instead of sleeping or passing client time.
    db.update_player(uid, [](Json& state) {
        auto& started = state.at("housing").at("jobs").at("1").at("startedAt");
        started = started.get<std::int64_t>() - 3600;
    });
    require(send("TakeFurnitureMakeReq", job, true).at("output_item_list")[0].at("item_id") == 801);
    require(send("FurnitureMakeReq", empty, false).at("make_info_list")[0].at("make_count") == 1);
    denied("TakeFurnitureMakeReq", job, "UNKNOWN_FURNITURE_JOB");
    denied("GetHomeLevelUpRewardReq", {{"level", 1}}, "HOME_LEVEL_REQUIRED");

    auto update = Json::parse(R"({"scene_arrangement_info":{
      "scene_id":301,"comfort_value":999,
      "block_arrangement_info_list":[{"block_id":1,"deploy_furniture_list":[
        {"furniture_id":801,"spawn_pos":{"x":1,"z":3},"spawn_rot":{"y":90}}
      ]}]
    }})");
    denied("HomeUpdateArrangementInfoReq", update, "HOME_EDIT_REQUIRED");
    send("HomeChangeEditModeReq", {{"is_enter_edit_mode", true}}, true);
    send("HomeEnterEditModeFinishReq", empty, true);
    auto invalid = update;
    invalid["scene_arrangement_info"]["block_arrangement_info_list"][0]["deploy_furniture_list"][0]["spawn_pos"]["x"] = 0.25;
    denied("HomeUpdateArrangementInfoReq", invalid, "INVALID_POSITION");
    send("HomeUpdateArrangementInfoReq", update, true);
    auto counts = send("GetFurnitureCurModuleArrangeCountReq", empty, false).at("furniture_arrange_count_list");
    require(counts.size() == 1 && counts[0].at("key") == 801 && counts[0].at("value") == 1);
    auto layout = send("HomeGetArrangementInfoReq", empty, false).at("scene_arrangement_info_list").front();
    require(layout.at("comfort_value") == 2);
    denied("HomeGetArrangementInfoReq", {{"scene_id_list", {302}}}, "UNKNOWN_HOME_SCENE");
    send("HomeUpdateArrangementInfoReq", {{"scene_arrangement_info", layout}}, true);
    const auto plan = send("HomeCreateBlueprintReq", {{"slot_id", 1}, {"scene_arrangement_info", layout}}, true);
    require(send("HomeGetBlueprintSlotInfoReq", empty, false).at("slot_info_list")[0] == plan.at("slot_info"));
    require(send("HomePreviewBlueprintReq", slot, false).at("scene_arrangement_info") == layout);
    denied("HomePreviewBlueprintReq", {{"slot_id", 1}, {"share_code", "external"}}, "INVALID_FIELDS");
    require(send("HomeDeleteBlueprintReq", slot, true) == slot);
    denied("HomePreviewBlueprintReq", slot, "UNKNOWN_BLUEPRINT");
    denied("HomeResourceTakeHomeCoinReq", empty, "HOME_EDIT_ACTIVE");
    send("HomeChangeEditModeReq", empty, true);
    require(send("GetHomeLevelUpRewardReq", {{"level", 1}}, true).at("level") == 1);
    denied("GetHomeLevelUpRewardReq", {{"level", 1}}, "REWARD_ALREADY_CLAIMED");
    db.update_player(uid, [](Json& state) {
        auto& since = state.at("housing").at("intervalStartedAt");
        since = since.get<std::int64_t>() - 3600;
    });
    auto coins = send("HomeResourceTakeHomeCoinReq", empty, true).at("home_coin");
    require(coins.at("store_limit") == 60 && coins.contains("next_refresh_time"));
    require(players.get(uid).state.at("inventory").at("810") == 60);
    require(tested.size() == protocol::handlers::housing_requests.size());
    for (auto name : protocol::handlers::housing_requests) require(tested.contains(name));
}
