#include "investigation.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

// The scene landmark is a meeting point. A live enemy exists only while its
// own encounter and wave are in progress, and its slot has positive HP.
bool alive(const Json& state, const Json& subject) {
    const auto& active = section(section(state, "combat"), "active");
    if (active.empty() || active.at("encounterId") != subject.at("encounterId") ||
        active.at("wave") != subject.at("wave")) return false;
    const auto slot = static_cast<std::size_t>(positive(subject.at("slot")) - 1);
    const auto& enemies = active.at("enemies");
    return slot < enemies.size() && enemies.at(slot).at("name") == subject.at("name") && enemies.at(slot).at("hp") > 0;
}

Json landmarks(Context& ctx, const Json& subjects) {
    fields(ctx.in, {}, {"city_id_list", "is_for_mark"});
    const auto& scenes = ctx.players.catalog().at("scenes");
    std::set<int> cities;
    if (ctx.in.contains("city_id_list")) {
        for (const auto& entry : batch(ctx.in, "city_id_list")) {
            const auto city = positive(entry);
            if (!scenes.contains(std::to_string(city))) throw Error("UNKNOWN_SCENE");
            if (!cities.insert(city).second) throw Error("DUPLICATE_ID");
        }
    }
    const auto& state = ctx.read();
    const auto& scene = section(state, "scene");
    const auto mark = ctx.in.value("is_for_mark", false);
    Json reply{{"is_for_mark", mark}};
    for (const auto& [index, subject] : subjects.items()) {
        const auto area = positive(subject.at("sceneId"));
        if (!cities.empty() && !cities.contains(area)) continue;
        const auto key = std::to_string(area);
        const bool visited = section(scene, "visited").contains(key) || scene.value("sceneId", 0) == area;
        if (mark && !visited) continue;
        const auto& point = subject.at("position");
        const auto monster = identifier(index);
        Json config{{"monster_id", monster}, {"scene_id", area}, {"group_id", subject.at("encounterId")}};
        Json detail{{"_monster_config", std::move(config)}, {"is_alive", alive(state, subject)},
                    {"pos", {{"x", point.at(0)}, {"y", point.at(1)}, {"z", point.at(2)}}}};
        reply["monster_list"].push_back({{"id", monster}, {"city_id", area},
                                         {"_investigation_monster_detail_list", Json::array({detail})}});
    }
    return reply;
}

Json codex(Context& ctx, const Json& subjects) {
    fields(ctx.in, {"codex_id_list"});
    const auto& ids = batch(ctx.in, "codex_id_list");
    const auto& records = section(section(ctx.read(), "investigation"), "codex");
    std::set<int> seen;
    auto counts = Json::array();
    for (const auto& value : ids) {
        const auto id = positive(value);
        if (!seen.insert(id).second) throw Error("DUPLICATE_ID");
        const auto key = std::to_string(id);
        if (!subjects.contains(key)) throw Error("UNKNOWN_INVESTIGATION_MONSTER");
        const auto& subject = subjects.at(key);
        const auto& saved = section(records, key);
        const bool match = !saved.empty() && saved.at("name") == subject.at("name") &&
                           saved.at("encounterId") == subject.at("encounterId");
        counts.push_back(match ? positive(saved.at("defeats")) : 0);
    }
    // Local convention for the supplied field 6 (repeated uint32).
    return {{"codex_id_list", ids}, {"EPMPBOOADMH", std::move(counts)}};
}
} // namespace

Json investigation_packet(Context& ctx) {
    if (ctx.request == "TakeInvestigationRewardReq") {
        fields(ctx.in, {"id"});
        ctx.change("investigation.claim", {{"investigationId", id(ctx.in, "id")}});
        return ctx.in;
    }
    if (ctx.request == "TakeInvestigationTargetRewardReq") {
        fields(ctx.in, {"quest_id"});
        ctx.change("investigation.target", {{"goalId", id(ctx.in, "quest_id")}});
        return ctx.in;
    }
    const auto& subjects = section(ctx.players.catalog().at("investigation"), "monsters");
    if (ctx.request == "GetInvestigationMonsterReq") return landmarks(ctx, subjects);
    if (ctx.request == "QueryCodexMonsterBeKilledNumReq") return codex(ctx, subjects);
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
