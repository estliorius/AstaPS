#include "../src/client/play.hpp"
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
} // namespace

int main() {
    try { test(); }
    catch (const client::detail::Rejected& e) { std::cerr << e.code << '\n'; return 1; }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
