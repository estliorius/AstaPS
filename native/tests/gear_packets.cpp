#include "../src/protocol/gear.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Gear packet assertion failed at line " + std::to_string(at.line()));
}

Json settings() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/gear.json");
    require(file.good());
    auto rules = Json::parse(file);
    return rules;
}
} // namespace

int main() {
    protocol::Registry registry;
    storage::Repository db(":memory:");
    domain::Players players(db, settings());
    protocol::Dispatcher dispatcher(registry, players);
    const auto uid = db.create_account("artisan", "test password", 42).uid;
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
        const auto response = std::string(request.substr(0, request.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode) == response);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        tested.insert(request);
        return registry.decode(response, reply.frame.body);
    };

    players.administer(uid, "avatar.grant", {{"avatarId", 7}});
    players.administer(uid, "inventory.give", {{"items", {{"101", 20}}}});
    for (auto type : {501, 501, 601, 602}) players.administer(uid, "equipment.grant", {{"itemId", type}});
    auto quote = Json::parse(R"({"target_weapon_guid":"1","item_param_list":[{"item_id":101,"count":5}]})");
    require(send("CalcWeaponUpgradeReturnItemsReq", quote, false).at("item_param_list")[0].at("count") == 3);
    quote["item_param_list"][0]["count"] = 25;
    denied("CalcWeaponUpgradeReturnItemsReq", quote, "INSUFFICIENT_ITEMS");
    const Json weapon{{"target_weapon_guid", "1"}};
    denied("WeaponPromoteReq", weapon, "GEAR_LEVEL_REQUIRED");
    players.execute(uid, "equipment.enhance", {{"id", 1}});
    require(send("WeaponPromoteReq", weapon, true).at("cur_promote_level") == 1);
    const Json refine{{"target_weapon_guid", "1"}, {"item_guid_list", {"2"}}};
    require(send("WeaponAwakenReq", refine, true).at("target_weapon_awaken_level") == 1);
    require(!players.get(uid).state.at("equipment").at("items").contains("2"));
    auto upgrade = Json::parse(R"({"target_reliquary_guid":"3","item_param_list":[{"item_id":101,"count":2}]})");
    require(send("ReliquaryUpgradeReq", upgrade, true).at("cur_level") == 2);
    denied("ReliquaryUpgradeReq", upgrade, "EQUIPMENT_COST_MISMATCH");
    const Json promotion{{"target_guid", "3"}, {"item_guid", "101"}};
    require(send("ReliquaryPromoteReq", promotion, true).at("cur_promote_level") == 1);
    const Json star{{"target_reliquary_guid", "4"}, {"_is_relic_starred", true}};
    require(send("_SetReliquaryStarStateReq", star, true) == star);
    const Json salvage{{"guid_list", {"3", "4"}}, {"target_count", 2}};
    denied("ReliquaryDecomposeReq", salvage, "EQUIPMENT_FAVORITE");
    send("_SetReliquaryStarStateReq", {{"target_reliquary_guid", "4"}}, true);
    require(send("ReliquaryDecomposeReq", salvage, true).at("guid_list") == salvage.at("guid_list"));
    require(players.get(uid).state.at("inventory").at("102") == 3);
    const auto filter = Json::parse(R"({
      "avatar_id":7,"reliquary_set_id_list":[41],
      "equip_filter_list":[{"equip_type":3,"main_affix_id":81,"affix_list":[82]}]
    })");
    send("SaveAvatarReliquaryFilterReq", {{"filter_settings", filter}}, true);
    denied("GetAvatarReliquaryFilterReq", {{"avatar_id_list", {8}}}, "AVATAR_NOT_OWNED");
    auto saved = send("GetAvatarReliquaryFilterReq", {{"avatar_id_list", {7}}}, false);
    require(saved.at("param_list").front() == filter);
    const auto preset = Json::parse(R"({
      "avatar_id":7,"index":1,"main_prop_type_map":[{"key":4,"value":84}],
      "priority_append_prop_type_list":[81],"sub_priority_append_prop_type_list":[82]
    })");
    send("SaveReliquaryWearCustomDataReq", {{"custom_data", preset}}, true);
    const Json avatar{{"avatar_id", 7}};
    require(send("GetReliquaryWearCustomDataReq", avatar, false).at("custom_data_list").front() == preset);
    const Json remove{{"avatar_id", 7}, {"index", 1}};
    require(send("DeleteReliquaryWearCustomDataReq", remove, true) == remove);
    require(send("GetReliquaryWearCustomDataReq", avatar, false).empty());
    require(tested.size() == protocol::handlers::gear_requests.size());
    for (auto name : protocol::handlers::gear_requests) require(tested.contains(name));
}
