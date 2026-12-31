#include "../src/client/play_rooms.hpp"
#include <io/xiaohua/protocol/frame.hpp>

#include <iostream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace io::xiaohua;
using Json = nlohmann::json;

void check(bool condition, std::source_location at = std::source_location::current()) {
    if (!condition) throw std::runtime_error("Scene view assertion failed at line " + std::to_string(at.line()));
}

struct Batch {
    protocol::Registry schema;
    Json time = {{"scene_id", 5}, {"scene_time", "15000"}};
    Json loc = Json::parse(R"({"scene_id":5,"player_loc_list":[{"uid":77,"pos":{"x":1,"z":-2}}]})");
    Json appear = Json::parse(R"({"appear_type":1,"entity_list":[
        {"entity_id":8,"entity_type":4,"life_state":1,"name":"private-marker","motion_info":{"pos":{}},
         "gadget":{"config_id":5,"gadget_id":5,"gadget_state":2,"is_enable_interact":true}},
        {"entity_id":9,"entity_type":3,"life_state":1,"motion_info":{"pos":{"x":-1}},"npc":{"npc_id":9}}
    ]})");
    Json ai = Json::parse(R"({"info_list":[{"entity_id":12,"has_path_to_target":true}],
                               "local_avatar_alerted_monster_list":[12]})");
    Json threat = Json::parse(R"({"combat_threat_info_map":{"12":{"ai_threat_map":{"77":3}}}})");
    Json cooldown = Json::parse(R"({"ai_cd_map":{"12":{"skill_group_cd_map":{"1":3},"skill_cd_map":{"1":6,"2":0}}}})");

    std::string frame(const char* name, const Json& data, const char* stamp = "16000") const {
        return protocol::Frame{schema.id(name).value(), schema.encode("PacketHead", {{"sent_ms", stamp}}),
                               schema.encode(name, data)}.serialize();
    }
    std::string world() const {
        return frame("SceneTimeNotify", time) + frame("ScenePlayerLocationNotify", loc) +
               frame("SceneEntityAppearNotify", appear);
    }
    std::string field() const {
        return world() + frame("EntityAiSyncNotify", ai) + frame("EvtAiSyncCombatThreatInfoNotify", threat) +
               frame("EvtAiSyncSkillCdNotify", cooldown);
    }
    Json read(const std::string& bytes, std::optional<std::int64_t> revision = 4) const {
        return client::detail::scene_view(schema, 77, {200, revision, bytes}, 4);
    }
    void reject(const std::string& bytes, std::string_view reason, std::optional<std::int64_t> revision = 4,
                std::source_location at = std::source_location::current()) const {
        try { read(bytes, revision); }
        catch (const client::detail::Rejected& e) {
            check(reason == e.code && e.conflict == (reason == "VERSION_CHANGED"), at);
            return;
        }
        check(false, at);
    }
};

void test() {
    Batch b;
    const auto raw = b.world();
    const auto world = b.read(raw);
    check(world.at("sceneFrames") == 3 && world.at("position") == Json::array({1, 0, -2}));
    check(world.at("entities").at("8").at("templateId") == 5 && world.at("entities").at("8").at("interactive"));
    check(world.at("entities").at("9").at("kind") == "npc");
    check(world.dump().find("private-marker") == std::string::npos && world.dump().find("uid") == std::string::npos);
    b.reject(raw, "VERSION_CHANGED", 5);
    b.reject(raw, "INVALID_REVISION", std::nullopt);
    b.reject(raw.substr(0, raw.size() - 1), "INCOMPLETE_SNAPSHOT");
    b.reject(b.frame("ScenePlayerLocationNotify", b.loc) + raw, "UNEXPECTED_NOTIFICATION");
    b.reject(b.frame("SceneTimeNotify", b.time) + b.frame("ScenePlayerLocationNotify", b.loc, "17000"),
             "INCONSISTENT_SNAPSHOT");
    auto broken = raw;
    broken.front() = 0;
    b.reject(broken, "INVALID_SCENE_FRAME");
    b.loc["player_loc_list"][0]["uid"] = 78;
    b.reject(b.world(), "SCENE_UID_MISMATCH");
    b.loc["player_loc_list"][0]["uid"] = 77;
    b.loc["scene_id"] = 6;
    b.reject(b.world(), "INCONSISTENT_SCENE");
    b.loc["scene_id"] = 5;
    b.appear["entity_list"][1]["entity_id"] = 8;
    b.reject(b.world(), "INVALID_SCENE_ENTITY");
    b.appear["entity_list"] = Json::array();
    check(b.read(b.world()).at("entities").empty());
    b.appear["entity_list"] = Json::parse(R"([
        {"entity_type":2,"entity_id":12,"life_state":1,"motion_info":{"pos":{"x":1}},
         "monster":{"monster_id":12,"config_id":12},"tag_list":["windup"],
         "fight_prop_list":[{"prop_type":1,"prop_value":3},{"prop_type":2,"prop_value":9}]}])");
    const auto field = b.read(b.field());
    const auto& foe = field.at("entities").at("12");
    check(field.at("sceneFrames") == 6 && foe.at("maxHp") == 9 && foe.at("hp") == 3);
    check(foe.at("path") && foe.at("alert") && foe.at("threat") == "windup");
    check(foe.at("attackIn") == 6 && foe.at("strikeIn") == 3 && foe.at("moveIn") == 0);
    b.reject(b.field() + b.frame("SceneTimeNotify", b.time), "TRAILING_SNAPSHOT");
    b.reject(b.world(), "INVALID_SCENE_ENTITY");
    auto& threats = b.threat["combat_threat_info_map"]["12"]["ai_threat_map"];
    threats["78"] = 3;
    b.reject(b.field(), "SCENE_UID_MISMATCH");
    threats.erase("78");
    threats["77"] = 2;
    b.reject(b.field(), "INCONSISTENT_SCENE_AI");
    b.cooldown["ai_cd_map"]["12"].erase("skill_group_cd_map");
    b.appear["entity_list"][0].erase("tag_list");
    check(b.read(b.field()).at("entities").at("12").at("threat") == "range");
    b.ai.erase("local_avatar_alerted_monster_list");
    threats["77"] = 1;
    check(b.read(b.field()).at("entities").at("12").at("threat") == "chase");
    b.ai["info_list"][0]["entity_id"] = 19;
    b.reject(b.field(), "INCONSISTENT_SCENE_AI");
}
void map_test() {
    const auto map = Json::parse(R"({
        "uid":77,"version":4,"sceneId":1,"position":[0,0,0],"at":123,
        "entities":[{"id":11,"name":"private","state":1,"available":true,"position":[0,0,1]}],
        "devices":[{"id":601001,"deviceId":601,"state":2,"available":false,"position":[1,0,1]}],
        "offers":[{"bargainId":81,"quote":7,"version":1,"terms":"private"}],
        "transit":{"layerId":91,"layers":[{"id":91}],"readyAt":0,
            "tracks":[{"id":81,"stations":[811,812],"curves":[8101]}],
            "stations":[{"id":811,"position":[0,0,0],"here":true},{"id":812,"position":[4,0,0],"here":false}]}
    })");
    auto read = [](const Json& data, std::int64_t version) {
        Json response{{"retcode", 0}, {"data", data}};
        return client::detail::map_view(77, {200, version, response.dump()}, 4);
    };
    const auto valid = read(map, 4);
    check(valid.at("interactions") == Json::array({11}) && valid.at("controls").empty());
    check(valid.dump().find("private") == std::string::npos);
    auto reject = [&](const char* path, const Json& value, std::string_view code, std::int64_t version = 4) {
        auto altered = map;
        altered[Json::json_pointer(path)] = value;
        try {
            (void)read(altered, version);
        } catch (const client::detail::Rejected& error) {
            check(code == error.code && error.conflict == (code == "VERSION_CHANGED"));
            return;
        }
        check(false);
    };
    reject("/uid", 78, "MAP_UID_MISMATCH");
    reject("/version", 3, "INVALID_REVISION");
    reject("/version", 5, "VERSION_CHANGED", 5);
    reject("/entities/0/id", 601001, "DUPLICATE_MAP_ID");
    reject("/devices/0/available", 1, "INVALID_MAP_DATA");
    reject("/position/0", 1.5, "INVALID_MAP_POSITION");
    reject("/transit/stations/0/here", false, "INVALID_TRANSIT_NETWORK");
    reject("/transit/tracks/0/stations/1", 815, "INVALID_TRANSIT_NETWORK");
    reject("/transit/tracks/0/curves", Json::array(), "INVALID_TRANSIT_PATH");
    reject("/transit/layerId", 92, "INVALID_TRANSIT_NETWORK");
    reject("/offers/0/quote", 0, "INVALID_MAP_ID");
    reject("/devices", Json(Json::size_type(17), nullptr), "INVALID_MAP_DATA");
}
void raid_test() {
    auto state = Json::parse(R"({
        "id":1,"dungeonId":5,"hostUid":77,"version":3,"phase":"active","public":false,
        "attempt":1,"expiresAt":500,"turnDeadline":60,"turnUid":77,"invites":[],"messages":[],
        "members":[{"uid":77,"avatarId":7,"ready":true},{"uid":78,"avatarId":8,"ready":true}],
        "fight":{"wave":2,"waveCount":2,"turn":3,"turnLimit":10,"enemies":[{"hp":9,"maxHp":10}],
          "members":[{"avatarId":77,"hp":60,"maxHp":100,"cooldowns":{"flare":0,"mend":0}},
                     {"avatarId":78,"hp":70,"maxHp":100,"cooldowns":{"flare":0,"mend":0}}]},
        "raid":{"count":3,"cursor":1,"cleared":1,
          "last":{"step":1,"won":true,"timeout":false},
          "prompt":{"step":2,"kind":"focus","deadline":60,"required":[77,78],"target":2,
                    "choices":{"78":2},"text":"private"}}
    })");
    auto project = [](const Json& source) {
        client::detail::RoomConsole rooms;
        Json event = Json::object();
        bool stale = false;
        rooms.resume({{{"room", source}, {"lobbies", Json::array()}}, "\"r3-u77\""}, 77, event, stale);
        return event.at("room").at("raid");
    };
    const auto raid = project(state);
    check(raid.at("prompt").at("choices").at("78") == 2 && raid.dump().find("private") == std::string::npos);
    auto reject = [&](const char* path, const Json& value) {
        auto altered = state;
        altered.at("raid")[Json::json_pointer(path)] = Json::parse(value.dump());
        try {
            (void)project(altered);
        } catch (const client::detail::Failure&) {
            return;
        }
        check(false);
    };
    reject("/count", 9);
    reject("/cleared", 2);
    reject("/prompt/step", 1);
    reject("/prompt/required/1", 79);
    reject("/prompt/target", 5);
    reject("/prompt/choices/078", 1);
    reject("/prompt/choices/78", 0);
    reject("/prompt/kind", "private");
    reject("/prompt/deadline", 61);
    reject("/prompt/required", Json::array({77}));
    reject("/prompt/choices/77", 2);
    const auto effect = Json::parse(R"({"kind":"exposed","turnsLeft":1,"step":1})");
    reject("/effect", effect);
    state.at("raid").erase("prompt");
    state.at("raid")["effect"] = effect;
    check(project(state).at("effect") == effect);
    reject("/effect/step", 2);
    reject("/effect/kind", "pressure");
    reject("/effect/turnsLeft", 5);
    reject("/effect/kind", "private");
    reject("/last/timeout", true);
}
void collection_test() {
    using namespace client::detail;
    protocol::Registry schema;
    Json page{{"schedule_id", 931}, {"gacha_type", 93}, {"title_textmap", "private"},
              {"gacha_times_limit", 3}, {"left_gacha_times", 3}, {"is_wish_item_enabled", true},
              {"is_new_wish", true}, {"wish_item_id_list", {9301, 9302}}, {"wish_max_progress", 3}};
    const auto wire = schema.encode("GetGachaInfoRsp", {{"gacha_info_list", Json::array({page})}, {"gacha_random", 1}});
    auto decoded = schema.decode("GetGachaInfoRsp", wire);
    const auto listing = commands::draw_listing(decoded);
    check(listing.at("free") && listing.at("sequence") == 1 && listing.dump().find("private") == std::string::npos);
    decoded.at("gacha_info_list").at(0).at("wish_item_id_list").at(1) = 9301U;
    try { (void)commands::draw_listing(decoded); check(false); } catch (const Failure&) {}

    auto state = Json::parse(R"({"profile":{"name":"private"},"draws":{"sequence":4,
        "albums":{"931":{"opened":true,"wishId":9301,"progress":0,"total":1,"owned":{"9301":1},
                        "terms":{"type":93,"guarantee":3,"cards":{"9301":{},"9302":{}}}}},
        "history":[{"scheduleId":931,"itemId":9301,"sequence":3,"slot":1,"name":"private",
                    "isNew":true,"guaranteed":false,"items":{"109":2},"at":50}]}})");
    const auto pull = commands::parse({"draws.pull", "93", "931", "1", "3"});
    const auto result = commands::collection_result(pull, state);
    check(result.at("draws").at("results").size() == 1 && result.dump().find("private") == std::string::npos);
    const auto history = commands::parse({"draws.history", "931"});
    auto read = [&](std::uint32_t uid, std::int64_t tag, std::int64_t known) {
        return commands::collection_view(history, uid, known, [&](ViewKind kind) {
            check(kind == ViewKind::player);
            Json data{{"uid", 77}, {"version", 9}, {"state", state}};
            return kcp::Response{200, tag, Json{{"retcode", 0}, {"data", data}}.dump()};
        });
    };
    check(read(77, 9, 9) == result);
    auto reject = [&](std::uint32_t uid, std::int64_t tag, std::int64_t known, std::string_view code) {
        try { (void)read(uid, tag, known); check(false); }
        catch (const Rejected& error) { check(code == error.code); }
    };
    reject(78, 9, 9, "PLAYER_UID_MISMATCH");
    reject(77, 8, 9, "INVALID_REVISION");
    reject(77, 9, 8, "VERSION_CHANGED");
    state.at("draws").at("history").at(0)["items"]["private"] = 1;
    reject(77, 9, 9, "INVALID_RESPONSE");
}
} // namespace

int main() {
    try { test(); map_test(); raid_test(); collection_test(); }
    catch (const client::detail::Failure& e) { std::cerr << e.code << '\n'; return 1; }
    catch (const client::detail::Rejected& e) { std::cerr << e.code << '\n'; return 1; }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
