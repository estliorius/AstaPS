#include "play_rooms.hpp"
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/support/json.hpp>

#include <array>
#include <istream>
#include <sstream>
#include <utility>

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;
using protocol::Frame;
using protocol::Registry;
using Revision = std::optional<std::int64_t>;

using commands::Command;
using commands::parse;
using commands::help;

std::uint32_t number(const Json& source, const char* key, bool zero = false) {
    if (zero && !source.contains(key)) return 0;
    const auto& value = source.at(key);
    require(value.is_number_unsigned() && (zero || value > 0) && value <= INT32_MAX);
    return value.get<std::uint32_t>();
}

Json position(const Json& coordinates) {
    require(coordinates.is_array() && coordinates.size() == 3);
    for (const auto& part : coordinates) {
        require(part.is_number_integer() && part <= 1'000'000 && (part.is_number_unsigned() || part >= -1'000'000));
    }
    return coordinates;
}

void identifier(const std::string& key) {
    require(!key.empty() && key.size() <= 10 && key.front() != '0' &&
            key.find_first_not_of("0123456789") == key.npos &&
            (key.size() < 10 || key <= "2147483647"));
}

void project_tasks(Json& event, const Json& state, const Command& cmd) {
    if (cmd.args.contains("questId")) {
        const auto id = cmd.args.at("questId").get<std::int32_t>();
        const auto key = std::to_string(id);
        auto& quest = event["quest"] = {{"id", id}, {"status", "inactive"}};
        if (state.contains("world") && state.at("world").contains("quests") &&
            state.at("world").at("quests").contains(key)) {
            const auto& saved = state.at("world").at("quests").at(key);
            quest["status"] = saved.contains("claimedAt") ? "claimed" : saved.contains("completedAt") ?
                              "completed" : "active";
            quest["progress"] = number(saved, "progress", true);
            quest["target"] = number(saved, "target");
        }
    }
    if (!state.contains("objectives")) return;
    auto& current = event["objectives"] = Json::object();
    const auto& records = state.at("objectives");
    require(records.is_object() && records.size() <= 12);
    for (const auto& [key, chapter] : records.items()) {
        identifier(key);
        auto& summary = current[key];
        summary["stage"] = number(chapter, "stage");
        const auto& progress = chapter.at("progress");
        require(progress.is_object() && progress.size() <= 8);
        for (const auto& [watcher, row] : progress.items()) {
            identifier(watcher);
            summary["goals"][watcher] = {{"submitted", number(row, "submitted", true)},
                                         {"pending", number(row, "pending", true)}};
        }
    }
}

const char* school(const Json& value) {
    for (const auto* label : {"ember", "frost", "stone"})
        if (value == label) return label;
    throw Failure{"INVALID_RESPONSE"};
}

std::int64_t seconds(const Json& value) {
    require(value.is_number_unsigned() && value <= 253402300799LL);
    return value.get<std::int64_t>();
}

void project_pulse(Json& details, const Json& run) {
    if (run.contains("reactions")) details["reactions"] = number(run, "reactions", true);
    if (!run.contains("lastPulse")) return;
    const auto& last = run.at("lastPulse");
    details["lastPulse"] = {{"avatarId", number(last, "avatarId")}, {"school", school(last.at("school"))},
                            {"at", seconds(last.at("at"))}, {"hits", number(last, "hits", true)},
                            {"damage", number(last, "damage", true)}, {"reactions", number(last, "reactions", true)}};
}

void project_field(Json& details, const Json& active) {
    project_pulse(details, active);
    const auto avatar = number(active.at("member"), "avatarId");
    details["avatarId"] = avatar;
    if (active.contains("party")) {
        const auto& party = active.at("party");
        const auto& bench = party.at("bench");
        require(bench.is_object() && !bench.empty() && bench.size() <= 3);
        for (const auto& [key, member] : bench.items()) {
            require(std::to_string(number(member, "avatarId")) == key && std::to_string(avatar) != key);
            details["bench"][key] = number(member, "hp", true);
        }
        details["nextSwitchAt"] = seconds(party.at("nextSwitchAt"));
    }
    const auto key = std::to_string(avatar);
    if (active.contains("attunements") && active.at("attunements").contains(key)) {
        const auto& active_school = active.at("attunements").at(key);
        details["school"] = school(active_school.at("school"));
        details["pulseReadyAt"] = seconds(active_school.at("readyAt"));
    }
    details["hp"] = number(active.at("member"), "hp", true);
    details["position"] = position(active.at("position"));
    if (active.contains("focus")) details["focus"] = position(active.at("focus"));
    if (active.contains("lock")) details["lock"] = number(active, "lock");
    if (active.contains("abilities")) {
        const auto& ids = active.at("abilities");
        require(ids.is_array() && ids.size() <= 4);
        for (const auto& id : ids) require(id.is_number_unsigned() && id > 0 && id <= 6);
        details["abilities"] = ids;
        details["nextCast"] = number(active, "nextCast");
    }
    if (active.contains("projectile")) {
        const auto& shot = active.at("projectile");
        details["projectile"] = {{"id", number(shot, "id")}, {"position", position(shot.at("position"))}};
    }
}

// Server-provided labels, scripts, log entries and raw inventory never cross
// the console boundary. Only validated numbers and local labels are emitted.
void project_state(Json& event, const Json& state, const Command& cmd) {
    project_tasks(event, state, cmd);
    if (cmd.name.starts_with("transit.")) project_transit(event, state, cmd.name, cmd.args);
    if (cmd.name == "story.review") {
        const auto id = cmd.args.at("storyId").get<std::int32_t>();
        const auto& story = state.at("stories").at(std::to_string(id));
        const auto stage = number(story, "stageId");
        require(stage != cmd.args.at("stageId"));
        event["story"] = {{"id", id}, {"stageId", stage},
                          {"status", story.contains("completedAt") ? "completed" : "active"}};
    }
    if (cmd.name == "team.switch" || cmd.name == "resonance.attune") {
        const auto avatar = number(state.at("world"), "activeAvatarId");
        event["avatarId"] = avatar;
        if (cmd.name == "resonance.attune") {
            const auto& effect = state.at("resonance").at("attuned").at(std::to_string(avatar));
            event["school"] = school(effect.at("school"));
            event["areaId"] = number(effect, "areaId");
        }
    }
    if (cmd.name == "bargains.offer") {
        const auto id = cmd.args.at("bargainId").get<std::int32_t>();
        const auto& record = state.at("bargains").at("records").at(std::to_string(id));
        require(record.at("bargainId") == id && record.at("version") == cmd.args.at("version") &&
                record.at("lastOffer") == cmd.args.at("price"));
        auto& deal = event["bargain"] = {{"id", id}, {"version", number(record, "version")},
                                         {"round", number(record, "round")}};
        for (const auto* label : {"counter", "cooldown", "complete"})
            if (record.at("status") == label) deal["status"] = label;
        require(deal.contains("status"));
        if (deal.at("status") == "complete") {
            deal["paid"] = number(record, "paid");
            deal["currencyId"] = number(record, "currencyId");
        } else {
            deal["readyAt"] = seconds(record.at("readyAt"));
            if (deal.at("status") == "counter") {
                deal["quote"] = number(record, "quote");
                deal["expiresAt"] = seconds(record.at("expiresAt"));
            }
        }
    }
    if (cmd.name == "dungeon.claim") {
        const auto id = cmd.args.at("dungeonId").get<std::int32_t>();
        const auto& run = state.at("dungeons").at(std::to_string(id));
        require(!run.contains("pendingRewards"));
        event["dungeon"] = {{"id", id}, {"clears", number(run, "clears")},
                            {"coopClears", number(run, "coopClears", true)}, {"pending", false}};
        if (run.contains("perfectRaids")) {
            const auto perfect = number(run, "perfectRaids", true);
            require(perfect <= event.at("dungeon").at("clears"));
            event["dungeon"]["perfectRaids"] = perfect;
        }
    }
    if (state.contains("scene") && state.at("scene").contains("sceneId")) {
        event["scene"] = number(state.at("scene"), "sceneId");
        if (state.at("scene").contains("position")) event["position"] = position(state.at("scene").at("position"));
    }
    if (state.contains("stories")) {
        auto stages = Json::object();
        for (const auto& [key, story] : state.at("stories").items()) {
            if (story.contains("completedAt")) continue;
            identifier(key);
            stages[key] = number(story, "stageId");
        }
        event["stages"] = std::move(stages);
    }
    for (const auto* section : {"combat", "field", "trials"}) {
        if (!state.contains(section)) continue;
        const auto& battle = state.at(section);
        const bool field = std::string_view(section) == "field";
        const bool trial = std::string_view(section) == "trials";
        const auto key = field ? "id" : trial ? "trialId" : "encounterId";
        if (battle.contains("active")) {
            const auto& active = battle.at("active");
            const auto& fight = trial ? active.at("fight") : active;
            Json details{{"id", number(active, key)}, {"result", "active"}, {"enemies", Json::array()}};
            if (field) project_field(details, active);
            else {
                details["turn"] = number(fight, "turn", true);
                require(fight.at("enemies").is_array() && fight.at("enemies").size() <= 6);
                details["hp"] = number(fight.at("members").at(0), "hp", true);
                details["wave"] = number(fight, "wave", true);
            }
            if (trial) {
                for (const auto* skill : {"basic", "flare", "guard", "mend"}) {
                    if (active.contains("requiredSkill") && active.at("requiredSkill") == skill)
                        details["requiredSkill"] = skill;
                    if (active.at("usedSkills").contains(skill))
                        details["usedSkills"][skill] = number(active.at("usedSkills"), skill);
                }
            }
            for (const auto& enemy : fight.at("enemies")) {
                auto& list = details.at("enemies");
                const auto target = field ? number(enemy, "entityId") : list.size() + 1;
                list.push_back({{"target", target}, {"hp", number(enemy, "hp", true)}});
                if (field) list.back()["position"] = position(enemy.at("position"));
                else project_intent(list.back(), enemy, fight);
            }
            event[section] = std::move(details);
        } else if (battle.contains("last")) {
            const auto& last = battle.at("last");
            const auto& outcome = last.at("result");
            for (const auto* label : {"win", "defeat", "retreat", "timeout", "objective"}) {
                if (outcome == label) event[section] = {{"id", number(last, key)}, {"result", label}};
            }
            if (field && event.contains(section)) project_pulse(event[section], last);
            if (trial && event.contains(section)) {
                const auto id = number(last, key);
                event[section]["rewardReady"] = battle.at("records").at(std::to_string(id)).contains("pending");
            }
        }
    }
}

void project_stories(Json& event, const Json& data) {
    constexpr std::array labels{"locked", "available", "active", "completed", "claimed"};
    auto stories = Json::object();
    if (data.contains("_anecdote_info_list")) {
        for (const auto& story : data.at("_anecdote_info_list")) {
            const auto id = std::to_string(number(story, "id"));
            const auto state = number(story, "state", true);
            require(state < labels.size() && !stories.contains(id));
            stories[id] = labels[state];
        }
    }
    event["stories"] = std::move(stories);
}

struct Packets {
    const Registry& schema;
    const std::string& token;
    int port;
    const Post& post;
    std::uint32_t sequence = 5;

    std::string frame(std::string_view name, const Json& args) {
        require(sequence < UINT32_MAX, "SEQUENCE_EXHAUSTED");
        const auto header = schema.encode("PacketHead", {{"client_sequence_id", ++sequence}});
        return Frame{schema.id(name).value(), header, schema.encode(name, args)}.serialize();
    }

    Json decode(const kcp::Response& reply, std::string_view name, std::uint32_t expected) const {
        require(reply.status == 200 && reply.revision && *reply.revision >= 0, "INVALID_REVISION");
        const auto response = Frame::parse(reply.body);
        require(response.opcode == schema.id(name), "UNEXPECTED_PACKET");
        const auto header = schema.decode("PacketHead", response.header);
        require(header.at("client_sequence_id") == expected, "SEQUENCE_MISMATCH");
        auto body = schema.decode(name, response.body);
        require(!body.contains("retcode") || body.at("retcode") == 0, "PACKET_REJECTED");
        return body;
    }

    // XK02 has a fixed turn count and a short idle deadline. Each command
    // uses a fresh two-turn stream with the authenticated session token.
    std::int64_t send(const Command& cmd, Revision expected, Json& event) {
        auto first = frame(cmd.operation, cmd.args);
        auto second = frame("_AnecdoteGetDataReq", Json::object());
        std::vector<kcp::Response> replies;
        if (port) {
            try {
                replies = kcp::exchange_many(port, {{token, expected, std::move(first)}, {token, {}, std::move(second)}});
            } catch (...) {
                throw Failure{"KCP_FAILED"};
            }
            require(!replies.empty(), "KCP_INCOMPLETE");
            if (replies[0].status != 200) rejected(replies[0].status, replies[0].body);
            require(replies.size() == 2 && replies[1].status == 200, "FOLLOWUP_FAILED");
        } else {
            replies.push_back(post(true, std::move(first), expected));
            try {
                replies.push_back(post(true, std::move(second), {}));
            } catch (const Rejected&) {
                throw Failure{"FOLLOWUP_FAILED"};
            }
        }
        std::string response(cmd.operation);
        response.replace(response.size() - 3, 3, "Rsp");
        const auto primary = decode(replies[0], response, sequence - 1);
        const auto summary = decode(replies[1], "_AnecdoteGetDataRsp", sequence);
        require(!expected || (*expected < INT64_MAX && *replies[0].revision == *expected + 1), "INVALID_REVISION");
        if (replies[0].revision != replies[1].revision) throw Rejected{"VERSION_CHANGED", true};
        event["request"] = cmd.operation;
        event["packets"] = 2;
        if (cmd.name == "needs") {
            const auto& info = primary.at("_lacking_resource_info");
            require(primary.at("quest_id") == cmd.args.at("quest_id"));
            for (const auto* key : {"_focused_parent_quest_id_list", "lacked_place_list"}) {
                if (!info.contains(key)) continue;
                const auto& ids = info.at(key);
                require(ids.is_array());
                for (const auto& id : ids) require(id.is_number_unsigned() && id > 0 && id <= INT32_MAX);
                event[key == std::string_view("lacked_place_list") ? "regions" : "prerequisites"] = ids;
            }
        }
        if (cmd.name == "draws.list") event["draws"] = commands::draw_listing(primary);
        project_stories(event, summary);
        return *replies[0].revision;
    }
};
} // namespace

[[noreturn]] void rejected(int status, std::string_view code) {
    if (status == 401) throw Failure{"UNAUTHORIZED"};
    if (status == 409) throw Rejected{"CONFLICT", true};
    if (status == 422) {
        for (const auto* reason : {"STORY_ALREADY_STARTED", "PREREQUISITE_NOT_MET", "STORY_NOT_STARTED",
                                   "REWARD_NOT_READY", "UNKNOWN_STORY", "STALE_STORY_SEQUENCE", "STALE_STORY_STAGE",
                                   "UNKNOWN_STORY_CHOICE", "AVATAR_NOT_OWNED", "INVALID_COMBAT_TARGET", "SKILL_COOLDOWN",
                                   "NO_ACTIVE_COMBAT", "NO_ACTIVE_FIELD", "FIELD_COOLDOWN", "NO_FIELD_TARGET",
                                   "FIELD_SKILL_COOLDOWN", "WRONG_FIELD_SCENE", "BATTLE_IN_PROGRESS",
                                   "FIELD_IN_PROGRESS", "LEVEL_REQUIRED", "ALREADY_FOCUSED", "NOT_FOCUSED",
                                   "INVALID_FIELD_STEP", "INVALID_FIELD_TARGET", "FIELD_MOVE_COOLDOWN",
                                   "CARDINAL_DIRECTION_REQUIRED", "DIRECTION_REQUIRED", "PROJECTILE_IN_FLIGHT",
                                   "ABILITIES_ALREADY_BOUND", "ABILITIES_NOT_BOUND", "REBIND_COOLDOWN",
                                   "UNCHANGED_ABILITIES", "ABILITY_NOT_EQUIPPED", "INVALID_CAST_SEQUENCE",
                                   "FIELD_CLAIM_REQUIRED", "REWARD_ALREADY_CLAIMED", "FULL_HEALTH",
                                   "UNKNOWN_FIELD", "FIELD_TOO_FAR", "UNKNOWN_QUEST", "OBJECTIVE_NOT_ACTIVE",
                                   "OBJECTIVE_STAGE_MISMATCH", "OBJECTIVE_CREDIT_REQUIRED", "TOO_MANY_ACTIVE_OBJECTIVES",
                                   "NO_ACTIVE_TRIAL", "TRIAL_IN_PROGRESS", "TRIAL_LOCKED", "TRIAL_CLOSED",
                                   "TRIAL_SKILL_LOCKED", "TRIAL_LIMIT", "TRIAL_CLAIM_REQUIRED", "UNKNOWN_TRIAL",
                                   "TRIAL_REWARD_NOT_READY", "ACTOR_MISMATCH", "ACTOR_STAGE_REQUIRED",
                                   "ACTOR_NOT_SPAWNED", "ACTOR_ALREADY_SPAWNED", "ENTITY_TOO_FAR", "ENTITY_ALREADY_USED",
                                   "SCENE_STEP_TOO_LARGE", "SCENE_OBSTRUCTED", "NOT_AN_INTERLUDE", "INTERLUDE_NOT_READY",
                                   "NOT_STORY_DELIVERY", "STORY_REGION_REQUIRED", "STORY_COST_MISMATCH",
                                   "INVENTORY_FULL", "INSUFFICIENT_ITEMS", "STACK_LIMIT", "DAILY_ALREADY_CLAIMED",
                                   "ACCOUNT_UNAVAILABLE", "ALREADY_INVITED", "ALREADY_IN_ROOM", "APPLICATION_COOLDOWN",
                                   "APPLICATION_LIMIT", "APPLICATION_NOT_FOUND", "APPLICATION_PENDING", "APPROVAL_REQUIRED",
                                   "COOP_ALREADY_STARTED", "COOP_NOT_STARTED", "COOP_POINT_MISMATCH", "COOP_UNAVAILABLE",
                                   "DUNGEON_CLAIM_REQUIRED", "DUNGEON_COOLDOWN", "DUNGEON_FULL", "DUNGEON_PARTY_SIZE",
                                   "HANDOFF_PENDING", "HANDOFF_USED", "HOST_REQUIRED", "INVALID_ROOM_PHASE",
                                   "INVITATION_LIMIT", "INVITATION_REQUIRED", "NOT_ALL_READY", "NOT_INVITED", "NOT_IN_ROOM",
                                   "PLAYER_DOWN", "PLAYER_NOT_DOWN", "PLAYER_OCCUPIED", "RELAY_ALREADY_ACTIVE",
                                   "RELAY_POINT_MISMATCH", "RELAY_REQUIRED", "RESCUE_EXHAUSTED", "RESCUE_EXPIRED",
                                   "REVIVE_ALREADY_BOUND", "REVIVE_EXHAUSTED", "REVIVE_NOT_BOUND", "REVIVE_POINT_MISMATCH",
                                   "REVIVE_UNAVAILABLE", "ROOM_EXPIRED", "ROOM_BATTLE_ACTIVE", "SELF_TARGET", "STORY_REQUIRED", "TARGET_DOWN",
                                   "TARGET_NOT_DOWN", "TARGET_NOT_IN_ROOM", "TURN_EXPIRED", "TURN_NOT_EXPIRED",
                                   "TURN_REQUIRED", "UNKNOWN_DUNGEON", "UNSUPPORTED_ROOM_VERSION",
                                   "BARGAIN_COMPLETED", "BARGAIN_LOCKED", "BARGAIN_COOLDOWN", "BARGAIN_TERMS_CHANGED",
                                   "BARGAIN_LIMIT", "BARGAIN_RAISE_REQUIRED", "UNKNOWN_BARGAIN", "UNKNOWN_STATION",
                                   "WRONG_SCENE", "FACILITY_OCCUPIED", "WATER_ACTIVE", "RESONANCE_UNCHANGED",
                                   "NOT_IN_ACTIVE_TEAM", "FIELD_PARTY_SIZE", "NO_FIELD_PARTY", "SWITCH_COOLDOWN",
                                   "ALREADY_ON_FIELD", "NOT_IN_FIELD_PARTY", "MEMBER_DEFEATED", "ATTUNEMENT_REQUIRED",
                                   "BEACON_ACTIVE", "BEACON_DIRECTION", "BEACON_EARLY", "BEACON_FINISHED",
                                   "BEACON_INACTIVE", "BEACON_INDEX", "BEACON_LIMIT", "BEACON_LOCKED", "BEACON_NO_REWARD",
                                   "BEACON_PATTERN", "BEACON_RUNNING", "BEACON_SEQUENCE", "BEACON_STALE", "BEACON_UNKNOWN",
                                   "BEACON_UNCHANGED", "BEACONS_DISABLED",
                                   "GALLERY_UNKNOWN_CARD", "GALLERY_UNKNOWN_TEMPLATE", "GALLERY_INVALID_PIECES",
                                   "GALLERY_UNKNOWN_PIECE", "GALLERY_PIECE_LOCKED", "GALLERY_DUPLICATE_SLOT",
                                   "GALLERY_SLOT_USED", "GALLERY_SLOT_EMPTY", "GALLERY_CLOSED", "GALLERY_NO_AVATAR",
                                   "GALLERY_CARD_LOCKED", "GALLERY_STALE", "GALLERY_UNCHANGED", "GALLERY_DISABLED",
                                   "HOUSING_DISABLED", "HOME_EDIT_ACTIVE", "HOME_REQUIRED", "HOME_CLOSED", "NOT_FRIENDS",
                                   "VISIT_OFFLINE", "VISIT_UNAVAILABLE", "INVALID_HOME_LAYOUT", "VISIT_CHANGED",
                                   "VISIT_CAPACITY", "VISIT_IN_PROGRESS", "NO_VISIT_REQUEST", "INVALID_VISIT_DECISION",
                                   "ADVISOR_STALE", "ADVISOR_UNCHANGED", "ADVISOR_LIMIT", "NO_RECOMMENDATION",
                                   "UNKNOWN_EQUIPMENT_TYPE", "EQUIPMENT_SLOT_CHANGED",
                                   "SCULPTURE_DISABLED", "SCULPTURE_LOCKED", "SCULPTURE_LAYER", "SCULPTURE_SITE",
                                   "SCULPTURE_STALE", "SCULPTURE_LIKED", "SCULPTURE_UNCHANGED", "SCULPTURE_NOT_SELECTED",
                                   "SCULPTURE_OCCUPIED", "SCULPTURE_COOLDOWN", "UNKNOWN_SCULPTURE", "UNKNOWN_MODEL",
                                   "INVALID_SCULPTURE", "FIREWORKS_DISABLED", "FIREWORKS_PATTERN", "FIREWORKS_STALE",
                                   "FIREWORKS_LOCKED", "FIREWORKS_ACTIVE", "FIREWORKS_COOLDOWN", "FIREWORKS_INCOMPLETE",
                                   "FIREWORKS_ORDER", "FIREWORKS_UNCHANGED", "UNKNOWN_SCHEME", "UNKNOWN_EFFECT",
                                   "INVALID_EFFECT",
                                   "DRAWS_DISABLED", "DRAW_WISH_CLOSED", "UNKNOWN_CARD", "DRAW_WISH_UNCHANGED",
                                   "DRAW_RULES_CHANGED", "DRAW_STALE", "DRAW_ALREADY_OPEN", "UNKNOWN_SCHEDULE",
                                   "DRAW_CLOSED", "CLOCK_ROLLBACK", "EXCHANGE_DISABLED", "EXCHANGE_STALE",
                                   "EXCHANGE_CLOSED", "EXCHANGE_SOLD_OUT", "EXCHANGE_FULL", "EXCHANGE_ENERGY",
                                   "EXCHANGE_MISSION", "EXCHANGE_CLAIMED", "EXCHANGE_NOT_READY",
                                   "RAID_UNAVAILABLE", "RAID_PENDING", "RAID_NOT_READY", "RAID_EXPIRED",
                                   "RAID_NOT_EXPIRED", "RAID_STEP_CHANGED", "RAID_ALREADY_ALIGNED", "OUT_OF_RANGE",
                                   "NOT_STORY_HISTORY", "STORY_HISTORY_PENDING", "PUBLIC_MATCH_COOLDOWN",
                                   "RESCUE_ALREADY_REQUESTED", "RESCUE_UNAVAILABLE", "UNKNOWN_TRACK", "UNKNOWN_MAP_LAYER",
                                   "MAP_LAYER_LOCKED", "STATION_REQUIRED", "TRANSFER_REQUIRED", "STALE_VEHICLE",
                                   "NOT_ABOARD", "VEHICLE_EXISTS", "SAME_STATION", "UNKNOWN_VEHICLE", "VEHICLE_COOLDOWN",
                                   "TRANSIT_DISABLED", "INVALID_TRANSIT_PATH", "HISTORY_FULL", "UNKNOWN_OFFER", "LIMIT_REACHED", "DAILY_DISABLED",
                                   "NO_ACTIVE_SCENE", "SCENE_NOT_READY", "CONNECTION_REQUIRED", "SNAPSHOT_TOO_LARGE"}) {
            if (reason == code) throw Rejected{reason};
        }
        throw Rejected{"ACTION_REJECTED"};
    }
    throw Failure{"REQUEST_FAILED"};
}

void Console::run(const Registry& schema, std::uint32_t uid, const std::string& token, int kcp_port,
                  std::int64_t revision, const Post& post, const ReadView& read_view, const AdvisorRead& advisor,
                  const VisitRequest& visit,
                  const RoomRequest& request_room,
                  const std::function<void()>& check_connection, const Reconnect& reconnect,
                  Json& report) const {
    Packets packets{schema, token, kcp_port, post};
    std::size_t commands = 0, errors = 0;
    bool stale = false, disconnected = false;
    RoomConsole rooms;
    Json offer;
    emit({{"event", "ready"}, {"version", revision}, {"edition", report.at("edition")},
          {"transport", report.at("transport")}, {"snapshotFrames", report.at("snapshotFrames")},
          {"hint", "help | status | quit"}});
    for (;;) {
        std::array<char, 514> line{};
        if (!input.getline(line.data(), line.size())) {
            if (input.eof() && !input.bad() && !input.gcount()) break;
            throw Failure{"COMMAND_INPUT_FAILED"};
        }
        auto size = static_cast<std::size_t>(input.gcount());
        if (!input.eof() && size) --size;
        if (size && line[size - 1] == '\r') --size;
        require(size <= 512, "COMMAND_INPUT_FAILED");
        std::istringstream stream(std::string(line.data(), size));
        std::vector<std::string> words;
        for (std::string word; stream >> word;) words.emplace_back(std::move(word));
        if (words.empty()) continue;
        if (words.size() == 1 && words[0] == "quit") break;
        ++commands;
        if (words.size() == 1 && words[0] == "help") {
            emit({{"event", "help"}, {"commands", help}});
            continue;
        }
        Json event{{"event", "command"}};
        try {
            const auto cmd = parse(words);
            event["command"] = cmd.name;
            // One explicit confirmation for the last reviewed plan only.
            // Any write, resync or reconnection requires another review.
            Json pending;
            if (cmd.name == "advisor.wear" || cmd.name == "gallery.publish") {
                pending = std::exchange(offer, Json{});
                if (disconnected) throw Rejected{"RECONNECT_REQUIRED"};
                if (stale) throw Rejected{"SYNC_REQUIRED"};
                const bool publish = cmd.name == "gallery.publish";
                if (pending.is_null() || pending.at("version") != revision || pending.at("command") != cmd.name ||
                    (publish ? pending.at("draft").at("slotId") != cmd.confirm_slot : pending.at("args") != cmd.args))
                    throw Rejected{publish ? "GALLERY_REVIEW_REQUIRED" : "ADVISOR_REVIEW_REQUIRED"};
            }
            if (cmd.write || cmd.name == "advisor" || cmd.name == "gallery.review" || cmd.name == "sync" ||
                cmd.name == "reconnect") offer = nullptr;
            if (cmd.name != "reconnect") {
                if (disconnected) throw Rejected{"RECONNECT_REQUIRED"};
                if (stale && cmd.write) throw Rejected{"SYNC_REQUIRED"};
                try {
                    check_connection();
                } catch (const Failure& failure) {
                    // Only a failed preflight proves that the user's command
                    // was never submitted. A lost write response remains fatal.
                    const std::string_view code = failure.code;
                    if (code != "CONNECTION_REQUIRED" && code != "TRANSPORT_FAILED" &&
                        code != "NODE_UNAVAILABLE") throw;
                    disconnected = true;
                    throw Rejected{failure.code};
                }
            }
            if (cmd.name == "reconnect") {
                disconnected = true;
                auto recovered = reconnect(revision);
                rooms.resume(recovered.room, uid, event, stale);
                stale = stale || recovered.revision != revision;
                revision = recovered.revision;
                event["reconnect"] = recovered.rebuilt ? "rebuilt" : "resumed";
                event["snapshotFrames"] = report.at("snapshotFrames");
                event["packets"] = recovered.rebuilt ? report.at("packets") : Json(0);
                event["selfUid"] = uid;
                disconnected = false;
            } else if (cmd.name.starts_with("room.")) {
                rooms.execute(cmd, request_room, uid, event, stale);
                event["selfUid"] = uid;
            } else if (cmd.name == "beacons.status") {
                event["beacons"] = commands::beacons_result(cmd, commands::read_player(uid, revision, read_view));
            } else if (cmd.name == "beacons.list") {
                event["beacons"] = commands::beacons_list(commands::read_catalog(read_view));
            } else if (cmd.name.starts_with("visit.")) {
                event["visit"] = commands::visit_result(cmd, visit(cmd.operation, cmd.args));
            } else if (cmd.name == "gallery.review") {
                const auto view = commands::gallery_result(cmd, commands::read_player(uid, revision, read_view));
                if (!stale && view.at("canPublish") == true)
                    offer = {{"version", revision}, {"command", "gallery.publish"}, {"draft", view.at("draft")}};
                event["gallery"] = view;
            } else if (cmd.name == "advisor") {
                event["advice"] = commands::advice_view(cmd, uid, revision, advisor);
                const auto& plan = event.at("advice");
                if (!stale && plan.at("canWear") == true)
                    offer = {{"version", revision}, {"command", "advisor.wear"},
                             {"args", {{"avatarId", plan.at("avatarId")}, {"ids", plan.at("ids")}}}};
            } else if (cmd.name == "battle") {
                auto state = commands::read_player(uid, revision, read_view);
                if (!state.contains("combat") || !state.at("combat").contains("active"))
                    throw Rejected{"NO_ACTIVE_COMBAT"};
                project_state(event, {{"combat", std::move(state.at("combat"))}}, cmd);
            } else if (cmd.name == "draws.history" || cmd.name == "exchange.list") {
                event.update(commands::collection_view(cmd, uid, revision, read_view));
            } else if (cmd.name == "map") {
                event.update(map_view(uid, read_view(ViewKind::map), revision));
            } else if (cmd.name == "scene") {
                // Publish only a complete snapshot. A read never acknowledges a
                // changed revision or clears an outstanding sync requirement.
                event.update(scene_view(schema, uid, read_view(ViewKind::snapshot), revision));
            } else if (cmd.packet) {
                auto version = packets.send(cmd, cmd.write ? Revision{revision} : Revision{}, event);
                if (!cmd.write && cmd.name != "sync" && version != revision) throw Rejected{"VERSION_CHANGED", true};
                revision = version;
                if (cmd.name == "sync") stale = false;
            } else {
                const Json body{{"action", cmd.operation}, {"args", cmd.args}};
                const auto reply = post(false, body.dump(), revision);
                require(reply.revision && revision < INT64_MAX && *reply.revision == revision + 1, "INVALID_REVISION");
                const auto response = support::document(reply.body, 4 * protocol::max_body_bytes);
                const auto& data = response.at("data");
                require(response.at("retcode") == 0 && data.at("version") == *reply.revision && data.at("uid") == uid);
                if (cmd.name.starts_with("draws.") || cmd.name.starts_with("exchange."))
                    event.update(commands::collection_result(cmd, data.at("state")));
                else if (cmd.name.starts_with("fireworks.") || cmd.name.starts_with("sculpture."))
                    event.update(commands::lights_result(cmd, data.at("state")));
                else if (cmd.name.starts_with("beacons."))
                    event["beacons"] = commands::beacons_result(cmd, data.at("state"));
                else if (cmd.name.starts_with("gallery.") || cmd.name == "home.enter") {
                    event["gallery"] = commands::gallery_result(cmd, data.at("state"));
                    if (cmd.name == "gallery.publish") require(event.at("gallery").at("exhibit") == pending.at("draft"));
                } else if (cmd.name == "advisor.wear")
                    event["worn"] = commands::verify_worn(cmd, data.at("state"));
                else project_state(event, data.at("state"), cmd);
                revision = *reply.revision;
            }
            event["ok"] = true;
        } catch (const Rejected& problem) {
            ++errors;
            stale = stale || problem.conflict;
            if (std::string_view(problem.code) == "CONNECTION_REQUIRED") disconnected = true;
            event["ok"] = false;
            event["error"] = problem.code;
        }
        event["version"] = revision;
        event["syncRequired"] = stale;
        const bool recovering = event.contains("command") && words.front() == "reconnect";
        if (recovering || (event.contains("command") && words.front().starts_with("room.")))
            event["roomSyncRequired"] = rooms.stale();
        if (recovering || disconnected) event["reconnectRequired"] = disconnected;
        emit(event);
    }
    report["commands"] = commands;
    report["rejected"] = errors;
    report["version"] = revision;
}
} // namespace io::xiaohua::client::detail
