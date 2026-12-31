#include "play_rooms.hpp"

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;
constexpr std::int64_t largest_id = 9007199254740991LL;

std::int64_t room_id(const std::string& text) {
    const auto end = text.data() + text.size();
    std::int64_t value{};
    const auto [pos, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || pos != end || value < 1 || value > largest_id || text != std::to_string(value))
        commands::invalid();
    return value;
}

std::int64_t number(const Json& value, std::int64_t low = 1, std::int64_t high = INT32_MAX) {
    require(value.is_number_unsigned() && value >= low && value <= high);
    return value.get<std::int64_t>();
}

bool flag(const Json& source, const char* name) {
    const auto& value = source.at(name);
    require(value.is_boolean());
    return value.get<bool>();
}

const Json& list(const Json& source, const char* name, std::size_t limit) {
    const auto& value = source.at(name);
    require(value.is_array() && value.size() <= limit);
    return value;
}

Json ids(const Json& source, const char* name, std::size_t limit) {
    auto out = Json::array();
    std::set<std::int64_t> seen;
    for (const auto& id : list(source, name, limit)) {
        require(seen.insert(number(id)).second);
        out.push_back(id);
    }
    return out;
}

Json identity(const Json& source) {
    return {{"id", number(source.at("id"), 1, largest_id)},
            {"version", number(source.at("version"), 1, largest_id)},
            {"hostUid", number(source.at("hostUid"))}, {"dungeonId", number(source.at("dungeonId"))},
            {"approval", source.contains("approval") && flag(source, "approval")}};
}

void project_fight(Json& out, const Json& source) {
    const auto& fight = source.at("fight");
    Json summary{{"turn", number(fight.at("turn"), 0, 200)}, {"turnLimit", number(fight.at("turnLimit"), 1, 200)},
                 {"wave", number(fight.at("wave"), 1, 8)}, {"waveCount", number(fight.at("waveCount"), 1, 8)},
                 {"enemies", Json::array()}};
    require(summary.at("wave") <= summary.at("waveCount") && summary.at("turn") <= summary.at("turnLimit"));
    for (const auto& enemy : list(fight, "enemies", 6)) {
        const auto hp = number(enemy.at("maxHp"));
        summary["enemies"].push_back({{"target", summary.at("enemies").size() + 1},
                                      {"hp", number(enemy.at("hp"), 0, hp)}, {"maxHp", hp}});
        project_intent(summary["enemies"].back(), enemy, fight);
    }
    out["fight"] = std::move(summary);
    // The combat snapshot keys fighters by player UID, even when several
    // players selected the same avatar template. A departed fighter may
    // still exist in an ended battle and is not part of the current roster.
    const auto& fighters = list(fight, "members", 4);
    for (auto& seat : out.at("members")) {
        auto it = std::find_if(fighters.begin(), fighters.end(), [&](const auto& fighter) {
            return number(fighter.at("avatarId")) == seat.at("uid");
        });
        require(it != fighters.end());
        const auto hp = number(it->at("maxHp"));
        seat["hp"] = number(it->at("hp"), 0, hp);
        seat["maxHp"] = hp;
        for (const auto* name : {"flare", "mend"})
            seat["cooldowns"][name] = number(it->at("cooldowns").at(name), 0);
    }
    if (source.contains("revive")) {
        const auto& point = source.at("revive");
        auto& revive = out["revive"] = {{"pointId", number(point.at("pointId"))},
                                        {"hpPercent", number(point.at("hpPercent"), 1, 100)},
                                        {"relayActive", flag(point, "relayActive")}};
        if (point.contains("relayPointId")) revive["relayPointId"] = number(point.at("relayPointId"));
    }
    if (source.contains("coop")) {
        const auto& point = source.at("coop");
        auto& coop = out["coop"] = {{"pointId", number(point.at("pointId"))},
                                    {"required", number(point.at("required"), 1, 4)},
                                    {"hpPercent", number(point.at("hpPercent"), 1, 100)},
                                    {"rescuesLeft", number(point.at("rescuesLeft"), 0)},
                                    {"qualified", flag(point, "qualified")},
                                    {"contributors", ids(point, "contributors", 4)},
                                    {"handedBy", ids(point, "handedBy", 4)}};
        for (const auto* name : {"startedBy", "handoffFrom"})
            if (point.contains(name)) coop[name] = number(point.at(name));
    }
}

Json project_raid(const Json& raid, const Json& room) {
    const auto count = number(raid.at("count"), 1, 8);
    const auto cursor = number(raid.at("cursor"), 0, count);
    Json result{{"count", count}, {"cursor", cursor}, {"cleared", number(raid.at("cleared"), 0, cursor)}};
    if (raid.contains("fullTeam")) result["fullTeam"] = flag(raid, "fullTeam");
    require(raid.contains("last") == (cursor > 0));
    if (raid.contains("last")) {
        const auto& source = raid.at("last");
        const bool won = flag(source, "won"), timeout = flag(source, "timeout");
        require(!(won && timeout) && number(source.at("step"), 1, count) == cursor);
        require(won ? result.at("cleared") > 0 : result.at("cleared") < cursor);
        result["last"] = {{"step", cursor}, {"won", won}, {"timeout", timeout}};
    }
    if (raid.contains("prompt")) {
        require(room.at("phase") == "active" && !raid.contains("effect"));
        const auto& source = raid.at("prompt");
        require(cursor < count && number(source.at("step"), 1, count) == cursor + 1);
        auto& prompt = result["prompt"] = {{"step", cursor + 1},
            {"deadline", number(source.at("deadline"), 1, 253402300799LL)},
            {"required", ids(source, "required", 4)}, {"choices", Json::object()}};
        require(prompt.at("deadline") == room.at("turnDeadline"));
        if (source.at("kind") == "focus") {
            prompt["kind"] = "focus";
            prompt["target"] = number(source.at("target"), 1, 4);
        } else {
            require(source.at("kind") == "spread" && !source.contains("target"));
            prompt["kind"] = "spread";
        }
        // Only canonical decimal keys for required participants are safe to
        // display. A failed attempt may legitimately have duplicate slots.
        const auto& choices = source.at("choices");
        const auto& required = prompt.at("required");
        require(!required.empty() && choices.is_object() && choices.size() < required.size());
        std::set<std::int64_t> standing;
        for (const auto& member : room.at("members"))
            if (member.at("hp") > 0) standing.insert(member.at("uid").get<std::int64_t>());
        require(standing.size() == required.size());
        for (const auto& participant : required) {
            const auto id = participant.get<std::int64_t>();
            require(standing.contains(id));
            const auto key = std::to_string(id);
            if (choices.contains(key)) prompt["choices"][key] = number(choices.at(key), 1, 4);
        }
        require(choices.size() == prompt.at("choices").size());
    }
    if (raid.contains("effect")) {
        const auto& source = raid.at("effect");
        require(cursor > 0 && number(source.at("step"), 1, count) == cursor);
        const auto* kind = result.at("last").at("won") == true ? "exposed" : "pressure";
        require(source.at("kind") == kind);
        result["effect"] = {{"step", cursor}, {"turnsLeft", number(source.at("turnsLeft"), 1, 4)}, {"kind", kind}};
    }
    return result;
}

Json project_room(const Json& source, std::uint32_t uid, const std::string& tag) {
    auto out = identity(source);
    std::string expected = "\"r" + std::to_string(out.at("version").get<std::int64_t>()) + "-u" + std::to_string(uid);
    std::set<std::int64_t> authors;
    for (const auto& message : list(source, "messages", 32)) authors.insert(number(message.at("uid")));
    for (const auto author : authors) expected += "-m" + std::to_string(author);
    out["invites"] = ids(source, "invites", 16);
    const bool host = out.at("hostUid") == uid;
    require(host || out.at("invites").empty());
    if (source.contains("applications")) {
        require(host);
        auto& applicants = out["applications"] = Json::array();
        for (const auto& item : list(source, "applications", 16)) {
            const auto id = number(item.at("uid"));
            expected += "-a" + std::to_string(id);
            applicants.push_back({{"uid", id}, {"expiresAt", number(item.at("expiresAt"), 1, 253402300799LL)}});
        }
    }
    require(tag == expected + '"', "INVALID_ROOM_TAG");
    for (const auto* phase : {"lobby", "active", "cleared", "abandoned", "defeat"})
        if (source.at("phase") == phase) out["phase"] = phase;
    require(out.contains("phase"));
    out["attempt"] = number(source.at("attempt"), 0, largest_id);
    out["public"] = flag(source, "public");
    out["expiresAt"] = number(source.at("expiresAt"), 1, 253402300799LL);
    std::set<std::int64_t> seated;
    for (const auto& member : list(source, "members", 4)) {
        const auto id = number(member.at("uid"));
        require(seated.insert(id).second);
        Json seat{{"uid", id}, {"avatarId", number(member.at("avatarId"))}, {"ready", flag(member, "ready")}};
        if (member.contains("reviveBound")) seat["reviveBound"] = flag(member, "reviveBound");
        if (member.contains("revivesLeft")) seat["revivesLeft"] = number(member.at("revivesLeft"), 0, 3);
        if (member.contains("rescueRequestedAt"))
            seat["rescueRequestedAt"] = number(member.at("rescueRequestedAt"), 0, 253402300799LL);
        out["members"].push_back(std::move(seat));
    }
    require(seated.contains(uid) && seated.contains(number(source.at("hostUid"))));
    if (out.at("phase") == "active") {
        auto actor = number(source.at("turnUid"));
        require(seated.contains(actor) && source.contains("fight"));
        out["turnUid"] = actor;
        out["turnDeadline"] = number(source.at("turnDeadline"), 1, 253402300799LL);
    }
    if (source.contains("rescueUntil")) out["rescueUntil"] = number(source.at("rescueUntil"), 1, 253402300799LL);
    if (source.contains("stageIndex")) {
        const auto count = number(source.at("stageCount"), 1, 4);
        out["stageCount"] = count;
        out["stageIndex"] = number(source.at("stageIndex"), 1, count);
        out["totalTurns"] = number(source.at("totalTurns"), 0, 200);
    }
    if (source.contains("fight")) project_fight(out, source);
    if (source.contains("raid")) out["raid"] = project_raid(source.at("raid"), out);
    return out;
}

Json project(const RoomReply& reply, std::uint32_t uid, std::int64_t after) {
    Json page{{"room", nullptr}, {"lobbies", Json::array()}};
    const auto& room = reply.data.at("room");
    const auto& lobbies = list(reply.data, "lobbies", 50);
    if (!room.is_null()) {
        require(lobbies.empty() && !reply.data.contains("next"));
        page["room"] = project_room(room, uid, reply.tag);
        return page;
    }
    require(reply.tag.empty(), "INVALID_ROOM_TAG");
    if (reply.data.contains("publicCooldown")) {
        const auto& ban = reply.data.at("publicCooldown");
        page["publicCooldown"] = {{"dungeonId", number(ban.at("dungeonId"))},
                                  {"expiresAt", number(ban.at("expiresAt"), 1, 253402300799LL)}};
    }
    auto previous = after;
    for (const auto& item : lobbies) {
        auto lobby = identity(item);
        require(lobby.at("id") > previous && lobby.at("hostUid") != uid);
        previous = lobby.at("id").get<std::int64_t>();
        lobby["count"] = number(item.at("count"), 1, 4);
        lobby["invited"] = flag(item, "invited");
        if (item.contains("public")) lobby["public"] = flag(item, "public");
        if (lobby.at("approval") == true) lobby["applied"] = flag(item, "applied");
        page["lobbies"].push_back(std::move(lobby));
    }
    if (reply.data.contains("next"))
        page["next"] = number(reply.data.at("next"), std::max(after + 1, previous), largest_id);
    return page;
}
} // namespace

commands::Command commands::room(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    if (n <= 2 && name == "room.sync")
        return {name, "sync", {{"after", n == 2 ? room_id(words[1]) : 0}}, false, false};
    if ((n == 3 || n == 4) && name == "room.create") {
        const auto mode = n == 4 ? words[3] : "private";
        if (mode != "private" && mode != "public" && mode != "approval") invalid();
        return {name, "create", {{"dungeonId", integer(words[1])}, {"avatarId", integer(words[2])},
                                 {"public", mode != "private"}, {"approval", mode == "approval"}}};
    }
    if (n == 3 && name == "room.align")
        return {name, "align", {{"step", integer(words[1], 1, 8)}, {"slot", integer(words[2], 1, 4)}}};
    if (n == 2 && name == "room.resolve")
        return {name, "resolve", {{"step", integer(words[1], 1, 8)}}};
    if (n == 2 && name == "room.quick")
        return {name, "quickOpen", {{"dungeonId", integer(words[1])}}};
    if (n == 1 && name == "room.aid") return {name, "callRescue", Json::object()};
    if (n == 3 && name == "room.match")
        return {name, "match", {{"dungeonId", integer(words[1])}, {"avatarId", integer(words[2])}}};
    if (n == 3 && name == "room.join")
        return {name, "join", {{"roomId", room_id(words[1])}, {"avatarId", integer(words[2])}}};
    if (n == 2 && (name == "room.apply" || name == "room.withdraw"))
        return {name, name == "room.apply" ? "apply" : "withdraw", {{"roomId", room_id(words[1])}}};
    if (n == 3 && name == "room.respond" && (words[2] == "accept" || words[2] == "reject"))
        return {name, "respond", {{"uid", integer(words[1])}, {"accept", words[2] == "accept"}}};
    if ((n == 2 || n == 3) && name == "room.ready" && (words[1] == "on" || words[1] == "off")) {
        Json args{{"ready", words[1] == "on"}};
        if (n == 3) args["avatarId"] = integer(words[2]);
        return {name, "ready", std::move(args)};
    }
    if (n == 2) {
        for (const auto* op : {"invite", "cancelInvite", "kick", "handoff", "rescue"})
            if (name == std::string("room.") + op) return {name, op, {{"uid", integer(words[1])}}};
        for (const auto* op : {"relay", "bindRevive", "startCoop"})
            if (name == std::string("room.") + op) return {name, op, {{"pointId", integer(words[1])}}};
    }
    if (n == 1) {
        for (const auto* op : {"start", "leave", "skip", "restart", "revive"})
            if (name == std::string("room.") + op) return {name, op, Json::object()};
    }
    if ((n == 2 || n == 3) && name == "room.turn") {
        auto turn = words;
        turn.front() = "turn";
        auto args = parse(turn).args;
        if (n == 3 && args.at("target") > 6) invalid();
        return {name, "turn", std::move(args)};
    }
    invalid();
}

void RoomConsole::execute(const commands::Command& cmd, const RoomRequest& send, std::uint32_t uid,
                          Json& event, bool& personal_stale) {
    const std::string_view operation = cmd.operation;
    std::int64_t after = 0;
    Json body;
    const Json* previous = page_.is_null() ? nullptr : &page_.at("room");
    if (!cmd.write) {
        after = cmd.args.at("after").get<std::int64_t>();
    } else {
        if (stale_) throw Rejected{"ROOM_SYNC_REQUIRED"};
        body = {{"action", cmd.operation}, {"args", cmd.args}};
        if (operation != "create" && operation != "match" && operation != "quickOpen") {
            if (page_.is_null()) {
                stale_ = true;
                throw Rejected{"ROOM_SYNC_REQUIRED"};
            }
            const Json* target = previous;
            if (cmd.args.contains("roomId")) {
                const auto& lobbies = page_.at("lobbies");
                auto it = std::find_if(lobbies.begin(), lobbies.end(), [&](const auto& lobby) {
                    return lobby.at("id") == cmd.args.at("roomId");
                });
                if (it == lobbies.end()) throw Rejected{"ROOM_NOT_LISTED"};
                target = &*it;
                body["args"].erase("roomId");
                if (operation == "apply") body["args"]["targetUid"] = target->at("hostUid");
            }
            if (target->is_null()) throw Rejected{"NOT_IN_ROOM"};
            body["roomId"] = target->at("id");
            body["version"] = target->at("version");
        }
    }

    RoomReply reply;
    try {
        reply = send(after, body);
    } catch (const Rejected& error) {
        // Some membership checks necessarily precede CAS on the server.
        const std::string_view code = error.code;
        if (code == "ROOM_CONFLICT" || code == "ROOM_EXPIRED" || code == "NOT_IN_ROOM" ||
            code == "ALREADY_IN_ROOM" || code == "INVITATION_REQUIRED" || code == "APPROVAL_REQUIRED")
            stale_ = true;
        throw;
    }
    auto next = project(reply, uid, after);
    const auto& room = next.at("room");
    if (cmd.write) {
        if (operation == "apply" || operation == "withdraw") {
            const auto version = number(reply.data.at("applicationVersion"), 1, largest_id);
            require(version > body.at("version"));
            next["applicationVersion"] = version;
        } else if (operation == "leave") {
            require(room.is_null());
        } else {
            require(!room.is_null());
            if (body.contains("roomId"))
                require(room.at("id") == body.at("roomId") && room.at("version") > body.at("version"));
            else
                require(room.at("dungeonId") == cmd.args.at("dungeonId"));
            if (operation == "align" || operation == "resolve") {
                const auto& raid = room.at("raid");
                if (operation == "align" && raid.contains("prompt") &&
                    raid.at("prompt").at("step") == cmd.args.at("step")) {
                    require(raid.at("prompt").at("choices").at(std::to_string(uid)) == cmd.args.at("slot"));
                } else {
                    const auto& last = raid.at("last");
                    require(last.at("step") == cmd.args.at("step") &&
                            last.at("timeout") == (operation == "resolve"));
                }
            }
            if (operation == "quickOpen")
                require(room.at("public") == false && room.at("phase") == "active" && room.at("hostUid") == uid &&
                        room.at("turnUid") == uid && room.at("members").size() == 1);
            if (operation == "callRescue") {
                const auto& members = room.at("members");
                require(std::any_of(members.begin(), members.end(), [&](const auto& seat) {
                    return seat.at("uid") == uid && seat.contains("rescueRequestedAt") && seat.at("hp") == 0;
                }));
            }
        }
    }
    accept(std::move(next), event, personal_stale);
}

void RoomConsole::resume(const RoomReply& reply, std::uint32_t uid, Json& event, bool& personal_stale) {
    auto next = project(reply, uid, 0);
    // An automatic refresh must not confirm an invitation, a new roster
    // or a new turn on behalf of the user. Preserve an earlier conflict.
    const bool confirm = stale_ || (page_.is_null() ? !next.at("room").is_null() :
        next.at("room") != page_.at("room") || next.at("lobbies") != page_.at("lobbies"));
    accept(std::move(next), event, personal_stale);
    stale_ = confirm;
}

void RoomConsole::accept(Json next, Json& event, bool& personal_stale) {
    const auto& room = next.at("room");
    const Json* previous = page_.is_null() ? nullptr : &page_.at("room");
    if (!room.is_null() && previous && !previous->is_null() && previous->at("id") == room.at("id"))
        require(room.at("version") >= previous->at("version"), "INVALID_ROOM_REVISION");
    // Settlement writes all players. A room reply cannot acknowledge a personal
    // revision. Do not repeatedly require sync for the same settled attempt.
    if (!room.is_null() && room.at("phase") == "cleared" &&
        (!previous || previous->is_null() || previous->at("id") != room.at("id") ||
         previous->at("phase") != "cleared" || previous->at("attempt") != room.at("attempt")))
        personal_stale = true;
    page_ = std::move(next);
    stale_ = false;
    event.update(page_);
}
} // namespace io::xiaohua::client::detail
