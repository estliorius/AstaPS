#include "packet_fixture.hpp"
#include "../src/protocol/presets.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"gear.json"}));
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    for (int type : {501, 502, 601, 602}) f.players.administer(f.uid, "equipment.grant", {{"itemId", type}});
    constexpr auto option = "SetReliquaryLockGeneralOptionReq";
    constexpr auto defaults = "SetReliquaryDefaultSchemeReq";
    constexpr auto reply = "GetReliquaryLockGeneralOptionRsp";
    constexpr auto read = "GetReliquaryLockGeneralOptionReq";
    constexpr auto filters = "ReliquaryFilterStateSaveNotify";
    constexpr auto filter_reply = "ReliquaryFilterStateNotify";
    constexpr auto save = "SaveReliquarySetSchemeReq";
    constexpr auto get = "GetReliquarySetSchemeReq";
    require(f.send(read, empty, false).empty());
    f.denied(option, {{"option_id", 5}}, "INVALID_LOCK_OPTION");
    f.denied(defaults, {{"reliquary_set_id", 99}}, "UNKNOWN_GEAR_SET");
    auto result = f.send(option, {{"option_id", 1}, {"is_open", true}}, true, reply);
    require(result.at("enabled_option_id_list") == Json::array({1}));
    result = f.send(defaults, {{"reliquary_set_id", 41}}, true, reply);
    require(result.at("disabled_reliquary_set_id_list") == Json::array({41}));
    require(f.send(read, empty, false) == result);
    f.send(defaults, {{"reliquary_set_id", 41}, {"is_open", true}}, true, reply);
    require(f.send(option, {{"option_id", 1}}, true, reply).empty());

    const auto slots = Json::parse(R"({"reliquary_filter_state_map":[{"key":3,"value":1},{"key":4,"value":3}]})");
    require(f.send(filters, slots, true, filter_reply) == slots);
    auto bad = slots;
    bad["reliquary_filter_state_map"][1]["key"] = 3;
    f.denied(filters, bad, "DUPLICATE_ID");
    bad["reliquary_filter_state_map"][1]["key"] = 99;
    f.denied(filters, bad, "INVALID_LOCK_FILTER");
    require(f.send(filters, empty, true, filter_reply).empty());

    const auto payload = Json::parse(R"({"reliquary_set_id":41,"scheme":{"scheme_id":1,"version":1,
        "main_prop_filter_list":[{"equip_type":3,"main_prop_type_list":[81]}],
        "append_prop_filter_list":[{"equip_type":3,"required_append_prop_list":[82],
        "optional_append_prop_list":[83],"min_count":1}]}})");
    require(f.send(save, payload).empty());
    const auto view = f.send(get, {{"reliquary_set_id_list", {41}}}, false);
    require(view.at("set_scheme_list").front().at("custom_scheme_list").front() == payload.at("scheme"));
    require(f.send(get, empty, false) == view);
    f.denied(get, {{"reliquary_set_id_list", {41, 41}}}, "DUPLICATE_ID");
    bad = payload;
    bad["scheme"]["version"] = 2;
    f.denied(save, bad, "INVALID_LOCK_SCHEME");
    bad = payload;
    bad["scheme"]["is_default"] = true;
    f.denied(save, bad, "INVALID_LOCK_SCHEME");
    bad = payload;
    bad["scheme"]["main_prop_filter_list"][0]["main_prop_type_list"] = {84};
    f.denied(save, bad, "INVALID_LOCK_SCHEME");

    f.players.execute(f.uid, "presets.save", {{"avatarId", 7}, {"index", 1}, {"name", "先锋"}, {"ids", {1, 3}}});
    const auto before = f.players.get(f.uid);
    const Json use{{"avatarId", 7}, {"index", 1}};
    domain::Players::Transaction tx(f.players, f.uid, before.version);
    tx.apply("presets.use", use);
    tx.apply("presets.protect", empty);
    const auto preview = tx.preview();
    require(f.players.get(f.uid).version == before.version && f.players.get(f.uid).state == before.state);
    require(preview.state.at("equipment").at("items").at("3").at("locked") == true);
    require(preview.state.at("equipment").at("items").at("4").at("locked") == false);
    f.players.execute(f.uid, "presets.use", use, before.version);
    require(f.players.execute(f.uid, "presets.protect", empty).state == preview.state);
    require(f.tested.size() == protocol::handlers::presets_requests.size());
    for (auto request : protocol::handlers::presets_requests) require(f.tested.contains(request));
}
