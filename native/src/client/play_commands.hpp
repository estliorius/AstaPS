#pragma once
#include "play.hpp"
#include <io/xiaohua/domain/abilities.hpp>

#include <algorithm>
#include <charconv>
#include <set>
#include <utility>
#include <vector>

namespace io::xiaohua::client::detail::commands {
using Json = nlohmann::json;

inline constexpr auto help =
    "help | status | sync | reconnect | scene | map | quit | needs STORY | start STORY | choose STORY STAGE SEQUENCE CHOICE | "
    "claim STORY | story.spawn STORY STAGE ENTITY | story.despawn STORY STAGE ENTITY | "
    "story.review STORY STAGE | story.continue STORY STAGE | story.deliver STORY STAGE ITEM COUNT [ITEM COUNT ...] | "
    "enter SCENE | scene.move X Y Z | interact ENTITY | daily.claim | shop.buy ID COUNT | craft ID COUNT | "
    "beacons.list | beacons.status | beacons.start COURSE VERSION practice/ranked | "
    "beacons.tap RUN INDEX SEQUENCE north/east/south/west | beacons.cancel RUN | beacons.settle RUN | "
    "beacons.claim COURSE | beacons.save SLOT VERSION WINDOW PASS OFFSET DIRECTION [OFFSET DIRECTION ...] | "
    "beacons.delete SLOT VERSION | "
    "home.enter | gallery.create SLOT TEMPLATE | gallery.enter SLOT | gallery.leave | gallery.template SLOT TEMPLATE | "
    "gallery.avatar AVATAR | gallery.picture AVATAR_OR_0 | gallery.card SCHEDULE ITEM/clear | "
    "gallery.outfit AVATAR SEQUENCE PIECE [PIECE ...]/clear | gallery.review | gallery.publish SLOT confirm | gallery.hide | "
    "visit.list | visit.request HOST | visit.respond GUEST VISIT accept/reject | visit.layout HOST VISIT | "
    "visit.leave HOST VISIT | visit.kick GUEST VISIT | "
    "advisor AVATAR | advisor.wear AVATAR INSTANCE [INSTANCE ...] | "
    "draws.list (free local collection) | draws.open TYPE SCHEDULE | draws.wish TYPE SCHEDULE ITEM_OR_0 | "
    "draws.pull TYPE SCHEDULE COUNT SEQUENCE | draws.history SCHEDULE | "
    "exchange.list [AFTER] | exchange.buy GOODS COUNT VERSION PURCHASED | exchange.refill | exchange.claim MISSION START_AT | "
    "quest.accept QUEST | quest.claim QUEST | objective.submit WATCHER COUNT [STAGE] | objective.cancel QUEST | "
    "sculpture.select TYPE MODEL on/off VERSION | sculpture.build MODEL LAYER X Y Z ICON DIRECTION VERSION [REPLACE_ID] | "
    "sculpture.like ENTITY | sculpture.remove ENTITY SCENE | fireworks.reform EFFECT COLOR HEIGHT SIZE VERSION | "
    "fireworks.launch SCHEME REPEAT INTERVAL VERSION EFFECT EFFECT [EFFECT ...] | "
    "battle | fight ENCOUNTER AVATAR | turn basic/flare/guard/mend [TARGET] | "
    "trials.enter TRIAL | trials.turn basic/flare/guard/mend [TARGET] | trials.exit | trials.claim TRIAL | "
    "team.switch AVATAR | resonance.attune SCENE AREA | bargains.offer ID PRICE TERMS_VERSION | "
    "field.start FIELD AVATAR [party] | field.switch AVATAR | field.pulse | field.move X Z | field.focus enter/update X Z | field.focus exit | "
    "field.lock TARGET_OR_0 | field.tick | field.retreat | field.claim FIELD | "
    "field.skill strike/burst/guard/mend/bolt/dash [TARGET] | field.prepare SKILL [SKILL ...] | "
    "field.change SKILL [SKILL ...] | field.invoke SKILL SEQUENCE [TARGET] | "
    "transit.call TRACK [STATION] | transit.ride SOURCE DEST | transit.layer LAYER | "
    "transit.leave ENTITY | transit.dismiss ENTITY | room.quick DUNGEON | room.aid | "
    "room.sync [AFTER] | room.create DUNGEON AVATAR [private/public/approval] | room.match DUNGEON AVATAR | "
    "room.join ROOM AVATAR | room.apply ROOM | room.withdraw ROOM | room.respond UID accept/reject | "
    "room.invite UID | room.cancelInvite UID | room.kick UID | room.leave | room.ready on/off [AVATAR] | "
    "room.align STEP SLOT | room.resolve STEP | "
    "room.start | room.turn basic/flare/guard/mend [TARGET] | room.skip | room.restart | "
    "room.relay POINT | room.bindRevive POINT | room.revive | room.startCoop POINT | "
    "room.handoff UID | room.rescue UID | dungeon.claim DUNGEON | "
    "field skill numbers 1=strike 2=burst 3=guard 4=mend 5=bolt 6=dash";

struct Command {
    std::string name;
    const char* operation;
    Json args;
    bool packet = false;
    bool write = true;
    std::int32_t confirm_slot = 0; // Local confirmation only. Never serialized.
};

[[noreturn]] inline void invalid() { throw Rejected{"INVALID_COMMAND"}; }

inline std::int32_t integer(const std::string& text, std::int32_t low = 1, std::int32_t high = INT32_MAX) {
    const auto end = text.data() + text.size();
    std::int32_t value{};
    const auto [pos, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || pos != end || value < low || value > high || text != std::to_string(value)) invalid();
    return value;
}

inline std::int32_t ability(const std::string& text) {
    const auto& names = domain::field::abilities;
    const auto found = std::find(names.begin(), names.end(), text);
    return found == names.end() ? integer(text, 1, static_cast<std::int32_t>(names.size())) :
                                  static_cast<std::int32_t>(found - names.begin()) + 1;
}

inline Command field(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    if (name == "field.start" && (n == 3 || (n == 4 && words[3] == "party"))) {
        Json args{{"fieldId", integer(words[1])}, {"avatarId", integer(words[2])}};
        if (n == 4) args["party"] = true;
        return {name, "field.start", std::move(args)};
    }
    if (n == 2 && name == "field.switch") return {name, "field.switch", {{"avatarId", integer(words[1])}}};
    if (n == 1 && name == "field.pulse") return {name, "field.pulse", Json::object()};
    if (n == 1 && name == "field.tick") return {name, "field.tick", Json::object()};
    if (n == 1 && name == "field.retreat") return {name, "field.retreat", Json::object()};
    if (n == 2 && name == "field.claim") return {name, "field.claim", {{"fieldId", integer(words[1])}}};
    if (n == 2 && name == "field.lock") return {name, "field.lock", {{"target", integer(words[1], 0)}}};
    auto coordinate = [&](std::size_t i) { return integer(words.at(i), -1'000'000, 1'000'000); };
    if (n == 3 && name == "field.move")
        return {name, "field.move", {{"position", {coordinate(1), 0, coordinate(2)}}}};
    if (n == 2 && name == "field.focus" && words[1] == "exit")
        return {name, "field.focus", {{"mode", "exit"}}};
    if (n == 4 && name == "field.focus" && (words[1] == "enter" || words[1] == "update")) {
        const auto x = coordinate(2), z = coordinate(3);
        if (!x && !z) invalid();
        return {name, "field.focus", {{"mode", words[1]}, {"forward", {x, 0, z}}}};
    }
    if (n >= 2 && n <= 5 && (name == "field.prepare" || name == "field.change")) {
        Json ids = Json::array();
        std::set<std::int32_t> unique;
        for (std::size_t i = 1; i < n; ++i) {
            const auto id = ability(words[i]);
            if (!unique.insert(id).second) invalid();
            ids.push_back(id);
        }
        return {name, name == "field.prepare" ? "field.prepare" : "field.change", {{"abilities", ids}}};
    }
    const bool invoke = name == "field.invoke";
    const std::size_t required = invoke ? 3 : 2;
    if ((invoke || name == "field.skill") && (n == required || n == required + 1)) {
        const auto id = ability(words[1]);
        Json args;
        if (invoke) args = {{"abilityId", id}, {"sequence", integer(words[2])}};
        else args = {{"skill", domain::field::ability_name(id)}};
        if (n > required) {
            if (id != 1 && id != 2 && id != 5) invalid();
            args["target"] = integer(words[required]);
        }
        return {name, invoke ? "field.invoke" : "field.skill", std::move(args)};
    }
    invalid();
}

Command room(const std::vector<std::string>& words);
Command beacons(const std::vector<std::string>& words);
Json beacons_result(const Command& cmd, const Json& state);
Json beacons_list(const Json& catalog);
Json read_catalog(const ReadView& read);
Command gallery(const std::vector<std::string>& words);
Json gallery_result(const Command& cmd, const Json& state);
Json visit_result(const Command& cmd, const Json& data);
Command equipment(const std::vector<std::string>& words);
Json advice_view(const Command& cmd, std::uint32_t uid, std::int64_t revision, const AdvisorRead& read);
Json verify_worn(const Command& cmd, const Json& state);
Command lights(const std::vector<std::string>& words);
Json lights_result(const Command& cmd, const Json& state);
Json read_player(std::uint32_t uid, std::int64_t revision, const ReadView& read);
Command collection(const std::vector<std::string>& words);
Json draw_listing(const Json& primary);
Json collection_view(const Command& cmd, std::uint32_t uid, std::int64_t revision, const ReadView& read);
Json collection_result(const Command& cmd, const Json& state);

inline Command parse(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto id = [&](std::size_t index) { return integer(words.at(index)); };
    if (n == 1 && name == "map") return {name, "connect/map", Json::object(), false, false};
    if (n == 3 && name == "story.review")
        return {name, "story.review", {{"storyId", id(1)}, {"stageId", id(2)}}};
    if ((n == 2 || n == 3) && name == "transit.call") {
        Json args{{"trackId", id(1)}};
        if (n == 3) args["stationId"] = id(2);
        return {name, "transit.call", std::move(args)};
    }
    if (n == 3 && name == "transit.ride")
        return {name, "transit.ride", {{"sourceId", id(1)}, {"destId", id(2)}}};
    if (n == 2 && name == "transit.layer") return {name, "transit.layer", {{"layerId", id(1)}}};
    if (n == 2 && (name == "transit.leave" || name == "transit.dismiss"))
        return {name, name == "transit.leave" ? "facilities.leave" : "facilities.dismiss", {{"entityId", id(1)}}};
    if (n == 2 && name == "team.switch") return {name, "team.switch", {{"avatarId", id(1)}}};
    if (n == 3 && name == "resonance.attune")
        return {name, "resonance.attune", {{"sceneId", id(1)}, {"areaId", id(2)}}};
    if (n == 4 && name == "bargains.offer")
        return {name, "bargains.offer", {{"bargainId", id(1)}, {"price", id(2)}, {"version", id(3)}}};
    if (name.starts_with("beacons.")) return beacons(words);
    if (name == "home.enter" || name.starts_with("gallery.") || name.starts_with("visit.")) return gallery(words);
    if (name == "advisor" || name == "advisor.wear") return equipment(words);
    if (name.starts_with("fireworks.") || name.starts_with("sculpture.")) return lights(words);
    if (name == "battle" && n == 1) return {name, "player", Json::object(), false, false};
    if (name.starts_with("draws.") || name.starts_with("exchange.")) return collection(words);
    if (name.starts_with("room.")) return room(words);
    if (n == 2 && name == "dungeon.claim") return {name, "dungeon.claim", {{"dungeonId", id(1)}}};
    if (name.starts_with("field.")) return field(words);
    if (n == 1 && name == "reconnect") return {name, "reconnect", Json::object(), false, false};
    if (n == 1 && name == "scene") return {name, "connect/scene", Json::object(), false, false};
    if (n == 1 && (name == "sync" || name == "status"))
        return {name, "PersonalLineAllDataReq", Json::object(), true, false};
    if (n == 2 && name == "needs")
        return {name, "GetQuestLackingResourceReq", {{"quest_id", id(1)}}, true, false};
    if (n == 2 && name == "start")
        return {name, "UnlockPersonalLineReq", {{"personal_line_id", id(1)}}, true};
    if (n == 2 && name == "claim")
        return {name, "_AnecdoteFinishReq", {{"_anecdote_id", id(1)}}, true};
    if (n == 5 && name == "choose") {
        const Json op{{"index", id(2)}, {"value", id(4)}};
        return {name, "QuestUpdateQuestVarReq",
                {{"parent_quest_id", id(1)}, {"quest_id", id(2)}, {"parent_quest_var_seq", id(3)},
                 {"quest_var_op_list", Json::array({op})}}, true};
    }
    if (n == 3 && name == "story.continue")
        return {name, "story.continue", {{"storyId", id(1)}, {"stageId", id(2)}}};
    if (n == 4 && (name == "story.spawn" || name == "story.despawn"))
        return {name, name == "story.spawn" ? "scene.spawn" : "scene.despawn",
                {{"storyId", id(1)}, {"stageId", id(2)}, {"entityId", id(3)}}};
    if (n >= 5 && n % 2 == 1 && name == "story.deliver") {
        Json cost = Json::object();
        for (std::size_t i = 3; i < n; i += 2) {
            const auto key = std::to_string(id(i));
            if (cost.contains(key)) invalid();
            cost[key] = id(i + 1);
        }
        return {name, "story.deliver", {{"storyId", id(1)}, {"stageId", id(2)}, {"items", cost}}};
    }
    if (n == 2 && name == "enter") return {name, "scene.enter", {{"sceneId", id(1)}}};
    if (n == 4 && name == "scene.move") {
        auto coordinate = [&](std::size_t i) { return integer(words[i], -1'000'000, 1'000'000); };
        return {name, "scene.move", {{"position", {coordinate(1), coordinate(2), coordinate(3)}}}};
    }
    if (n == 2 && name == "interact") return {name, "scene.interact", {{"entityId", id(1)}}};
    if (n == 1 && name == "daily.claim") return {name, "daily.claim", Json::object()};
    if (n == 3 && (name == "shop.buy" || name == "craft"))
        return {name, name == "craft" ? "craft" : "shop.buy", {{"id", id(1)}, {"count", id(2)}}};
    if (n == 2 && name == "quest.accept") return {name, "quest.accept", {{"questId", id(1)}}};
    if (n == 2 && name == "quest.claim") return {name, "quest.claim", {{"questId", id(1)}}};
    if (n == 2 && name == "objective.cancel") return {name, "objective.cancel", {{"questId", id(1)}}};
    if ((n == 3 || n == 4) && name == "objective.submit") {
        Json args{{"watcherId", id(1)}, {"count", id(2)}};
        if (n == 4) args["stage"] = id(3);
        return {name, "objective.submit", std::move(args)};
    }
    if (n == 3 && name == "fight") return {name, "combat.start", {{"encounterId", id(1)}, {"avatarId", id(2)}}};
    if (n == 2 && name == "trials.enter") return {name, "trials.enter", {{"trialId", id(1)}}};
    if (n == 2 && name == "trials.claim") return {name, "trials.claim", {{"trialId", id(1)}}};
    if (n == 1 && name == "trials.exit") return {name, "trials.exit", Json::object()};
    if ((n == 2 || n == 3) && (name == "turn" || name == "trials.turn")) {
        const auto& skill = words[1];
        if (skill != "basic" && skill != "flare" && (n == 3 || (skill != "guard" && skill != "mend"))) invalid();
        Json args{{"skill", skill}};
        if (n == 3) args["target"] = id(2);
        return {name, name == "turn" ? "combat.turn" : "trials.turn", std::move(args)};
    }
    invalid();
}
} // namespace io::xiaohua::client::detail::commands
