#include <io/xiaohua/domain/rooms.hpp>
#include "raid.hpp"
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/hazards.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>

namespace io::xiaohua::domain {
namespace {
using rule_data::fields;
using rule_data::section;
using storage::Player;
using storage::Room;
constexpr std::int64_t lifetime = 1800;
constexpr std::int64_t max_revision = 9007199254740991LL;
int run_format(const Json& state) {
    if (state.contains("raid")) return 4;
    return state.contains("coop") ? 3 : 2;
}

// Legacy room workers pass fight directly to combat::party_turn, which
// rejects unknown keys. Keeping the version inside that strict document
// prevents a legacy worker from awarding the whole dungeon on stage one.
void check_run_format(const Json& state) {
    const bool staged = state.contains("stageIndex");
    const auto& def = section(state, "definition");
    const bool configured = def.contains("nextStages") || def.contains("revive") || def.contains("coop") || def.contains("raid");
    if (def.contains("coop") != state.contains("coop")) throw Error("UNSUPPORTED_ROOM_VERSION");
    const bool marked = state.contains("fight") && state.at("fight").contains("roomRulesVersion");
    if (staged != configured || staged != marked) throw Error("UNSUPPORTED_ROOM_VERSION");
    if (marked) {
        const auto& version = state.at("fight").at("roomRulesVersion");
        if (!version.is_number_integer() || version != run_format(state)) throw Error("UNSUPPORTED_ROOM_VERSION");
    }
    raid::check(state);
}

std::int64_t wall_clock() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::int64_t checked_time(const Rooms::TimeSource& clock) {
    const auto now = clock();
    if (now < 0 || now > 253401696000) throw Error("INVALID_TIME");
    return now;
}

auto seat(Json& members, std::int32_t uid) {
    return std::find_if(members.begin(), members.end(), [&](const auto& m) { return m.at("uid") == uid; });
}

bool invited(const Json& state, std::int32_t uid) {
    const auto& list = state.at("invites");
    return std::find(list.begin(), list.end(), uid) != list.end();
}

void require_phase(const Json& state, std::string_view phase) {
    if (state.at("phase") != std::string(phase)) throw Error("INVALID_ROOM_PHASE");
}

void require_host(const Json& state, std::int32_t uid) {
    if (state.at("hostUid") != uid) throw Error("HOST_REQUIRED");
}

void require_free_player(const Player& player) {
    if (activity::battle_active(player.state) || facilities::occupied(player.state) || hazards::active(player.state))
        throw Error("PLAYER_OCCUPIED");
}

void end_battle(Json& state, std::string_view phase) {
    state["phase"] = phase;
    if (state.contains("raid")) state.at("raid").erase("prompt");
    state.erase("turnUid");
    state.erase("turnDeadline");
}

void remove_member(Json& state, std::int32_t uid) {
    auto& members = state.at("members");
    auto it = seat(members, uid);
    if (it == members.end()) throw Error("NOT_IN_ROOM");
    if (state.at("phase") == "active" || state.contains("rescueUntil")) {
        end_battle(state, "abandoned");
        state.erase("rescueUntil");
    }
    members.erase(it);
    if (state.at("hostUid") == uid && !members.empty()) {
        state.at("hostUid") = members.front().at("uid");
        state.at("invites").clear();
    }
}

void rotate(Json& state, std::int32_t uid, std::int64_t now) {
    auto& team = state.at("fight").at("members");
    auto it = std::find_if(team.begin(), team.end(), [&](const auto& m) { return m.at("avatarId") == uid; });
    if (it == team.end()) throw Error("INVALID_ROOM_STATE");
    for (std::size_t i = 0; i < team.size(); ++i) {
        if (++it == team.end()) it = team.begin();
        if (number(it->at("hp")) > 0) {
            state["turnUid"] = positive(it->at("avatarId"));
            state["turnDeadline"] = now + number(state.at("definition").at("turnSeconds"), 5, 300);
            return;
        }
    }
    throw Error("INVALID_ROOM_STATE");
}

Json member(std::int32_t uid, std::int32_t avatar_id) {
    return {{"uid", uid}, {"avatarId", avatar_id}, {"ready", false}};
}
} // namespace

Rooms::Rooms(Players& players, TimeSource clock)
    : players_(players), store_(players.repository_), clock_(clock ? std::move(clock) : TimeSource(wall_clock)) {}

void Rooms::purge() { store_.purge(checked_time(clock_)); }

const Json& Rooms::definition(std::int32_t id) const {
    const auto& table = players_.catalog().at("dungeons");
    auto it = table.find(std::to_string(id));
    if (it == table.end()) throw Error("UNKNOWN_DUNGEON");
    return *it;
}

const Json& Rooms::encounter(const Json& def) const {
    const auto& table = players_.catalog().at("combat").at("encounters");
    auto it = table.find(std::to_string(positive(def.at("encounterId"))));
    if (it == table.end()) throw Error("UNKNOWN_ENCOUNTER");
    return *it;
}

Json Rooms::describe(const Room& room, std::int32_t uid, std::int64_t now) const {
    check_run_format(room.state);
    auto state = room.state;
    state["id"] = room.id;
    state["version"] = room.version;
    state["expiresAt"] = room.expires;
    state.erase("definition");
    if (state.at("hostUid") != uid) state.at("invites").clear();
    if (state.at("hostUid") == uid && state.value("approval", false) && state.at("phase") == "lobby") {
        state["applications"] = Json::array();
        for (const auto& application : store_.applications(room, now)) {
            state["applications"].push_back({{"uid", application.uid}, {"expiresAt", application.expires}});
        }
    }
    if (state.contains("fight")) {
        state.at("fight").erase("roomRulesVersion");
        state.at("fight")["waveCount"] = state.at("fight").at("waves").size();
        state.at("fight").erase("waves");
        state.at("fight").erase("rewards");
    }
    std::map<std::int32_t, bool> visible;
    auto& messages = state.at("messages");
    auto first = std::remove_if(messages.begin(), messages.end(), [&](const auto& msg) {
        const auto from = positive(msg.at("uid"));
        if (!visible.contains(from)) visible[from] = from == uid || store_.can_share(uid, from);
        return !visible.at(from);
    });
    messages.erase(first, messages.end());
    return state;
}

std::optional<storage::MatchCooldown> Rooms::cooldown(std::int32_t uid) const {
    return store_.cooldown(uid, checked_time(clock_));
}

Json Rooms::view(std::int32_t uid, std::int64_t after) const {
    const auto now = checked_time(clock_);
    Json response{{"room", nullptr}, {"lobbies", Json::array()}};
    if (auto room = store_.current(uid, now)) {
        response["room"] = describe(*room, uid, now);
        return response;
    }
    if (const auto limit = store_.cooldown(uid, now))
        response["publicCooldown"] = {{"dungeonId", limit->dungeon}, {"expiresAt", limit->expires}};
    auto rooms = store_.available(uid, now, after);
    if (rooms.size() > 50) {
        rooms.pop_back();
        response["next"] = rooms.back().id;
    }
    for (const auto& room : rooms) {
        const auto& state = room.state;
        const auto dungeon = positive(state.at("dungeonId"));
        const auto key = std::to_string(dungeon);
        if (state.at("phase") != "lobby" || !players_.catalog().at("dungeons").contains(key)) continue;
        const bool approval = state.value("approval", false);
        const bool pending = approval && !store_.applications(room, now, uid).empty();
        // A player can still withdraw when someone else filled the last seat.
        if (!pending && state.at("members").size() >= definition(dungeon).at("maxPlayers").get<std::size_t>()) continue;
        const auto host = positive(state.at("hostUid"));
        Json lobby{{"id", room.id}, {"version", room.version}, {"dungeonId", dungeon},
            {"public", state.at("public")}, {"hostUid", host},
            {"count", state.at("members").size()}, {"invited", invited(state, uid)}};
        if (approval) {
            lobby["approval"] = true;
            lobby["applied"] = pending;
        }
        response["lobbies"].push_back(std::move(lobby));
    }
    return response;
}

Player Rooms::inspect(std::int32_t uid, std::int32_t avatar_id, const Json& state, std::int64_t now) const {
    auto player = players_.get(uid);
    const auto id = positive(state.at("dungeonId"));
    const auto& def = definition(id);
    dungeons::eligible(player.state, id, def, now);
    if (number(player.state.at("profile").at("level"), 1, 255) < encounter(def).value("minLevel", 1))
        throw Error("LEVEL_REQUIRED");
    if (!section(section(player.state, "world"), "avatars").contains(std::to_string(avatar_id)))
        throw Error("AVATAR_NOT_OWNED");
    return player;
}

void Rooms::begin(Json& state, std::vector<Player>& snapshots, std::int64_t now) const {
    const auto& def = definition(positive(state.at("dungeonId")));
    auto count = state.at("members").size();
    if (count < def.at("minPlayers").get<std::size_t>() || count > def.at("maxPlayers").get<std::size_t>())
        throw Error("DUNGEON_PARTY_SIZE");
    auto team = Json::array();
    for (const auto& entry : state.at("members")) {
        if (!entry.at("ready").get<bool>()) throw Error("NOT_ALL_READY");
        const auto uid = positive(entry.at("uid"));
        const auto avatar = positive(entry.at("avatarId"));
        snapshots.emplace_back(inspect(uid, avatar, state, now));
        require_free_player(snapshots.back());
        team.push_back(combat::party_member(snapshots.back().state, uid, avatar));
    }
    state["definition"] = def;
    state["fight"] = combat::party_start(encounter(def), positive(def.at("encounterId")), team, now);
    dungeons::prepare_run(state, players_.catalog());
    state["phase"] = "active";
    state["attempt"] = number(state.at("attempt"), 0, max_revision-1) + 1;
    state["turnUid"] = state.at("members").front().at("uid");
    state["turnDeadline"] = now + positive(def.at("turnSeconds"));
    raid::begin(state, now);
    state.at("invites").clear();
}

bool Rooms::turn(Room& room, std::int32_t uid, const Json& args, bool skip,
                 std::vector<Player>& snapshots, std::int64_t now) const {
    auto& state = room.state;
    require_phase(state, "active");
    const auto actor = positive(state.at("turnUid"));
    const auto deadline = number(state.at("turnDeadline"), 0, 253402300799);
    if (skip) {
        fields(args, {});
        if (now < deadline) throw Error("TURN_NOT_EXPIRED");
    } else {
        if (uid != actor) throw Error("TURN_REQUIRED");
        if (now >= deadline) throw Error("TURN_EXPIRED");
    }
    auto& fight = state.at("fight");
    // update checked the marker. Only the private working copy is unwrapped.
    fight.erase("roomRulesVersion");
    const auto result = combat::party_turn(fight, actor, skip ? Json{{"skill", "guard"}} : args, now,
                                           raid::tempo(state));
    raid::tick(state);
    dungeons::record_turn(state, actor, skip);
    if (state.contains("totalTurns")) state.at("totalTurns") = number(state.at("totalTurns"), 0, 199) + 1;
    if (result.empty()) {
        rotate(state, actor, now);
        raid::open(state, now);
        return false;
    }
    if (result == "defeat") {
        end_battle(state, "defeat");
        dungeons::rescue_window(state, now);
        return false;
    }
    if (result != "win") throw Error("INVALID_ROOM_STATE");
    if (dungeons::advance_stage(state, now)) {
        rotate(state, actor, now);
        raid::open(state, now);
        return false;
    }
    // Each run has one durable room revision. No member's record is published
    // until the room and all players can commit together, including loot,
    // retroactive scene flags and quest progress.
    for (const auto& entry : state.at("members"))
        snapshots.push_back(players_.get(positive(entry.at("uid"))));
    // A concurrent winner can settle between the initial room read and the
    // per-player reads. Report stale intent before interpreting the winner's
    // newly acquired cooldown or pending loot as a failure of this run.
    store_.expect_revision(room, now);
    for (auto& player : snapshots) {
        const auto bonus = dungeons::coop_reward(state, player.uid);
        players_.rules_.clear_dungeon(player.state, positive(state.at("dungeonId")),
                                      bonus ? *bonus : state.at("definition"), room.id,
                                      number(state.at("attempt"), 1, max_revision),
                                      positive(state.value("totalTurns", fight.at("turn"))), now);
    }
    end_battle(state, "cleared");
    return true;
}

Json Rooms::current(std::int32_t uid) const {
    const auto now = checked_time(clock_);
    if (auto room = store_.current(uid, now)) return describe(*room, uid, now);
    return nullptr;
}

std::int64_t Rooms::apply(std::int32_t uid, std::int32_t host, std::int64_t version) {
    const auto room = store_.current(host, checked_time(clock_));
    if (!room || room->state.at("hostUid") != host || !room->state.value("approval", false))
        throw Error("APPROVAL_REQUIRED");
    const auto response = update(uid, {{"action", "apply"}, {"roomId", room->id}, {"version", version},
                                      {"args", {{"targetUid", host}}}});
    return number(response.at("applicationVersion"), 1, max_revision);
}

Json Rooms::execute(std::int32_t uid, const Json& command) {
    if (command.at("action") != "match") return update(uid, command);
    fields(command, {"action", "args"});
    const auto& args = command.at("args");
    fields(args, {"dungeonId", "avatarId"});
    const auto id = positive(args.at("dungeonId"));
    const auto avatar = positive(args.at("avatarId"));
    const auto capacity = positive(definition(id).at("maxPlayers"));
    for (int attempt = 0; attempt < 6; ++attempt) {
        const auto now = checked_time(clock_);
        if (store_.current(uid, now)) throw Error("ALREADY_IN_ROOM");
        const auto candidate = store_.match(uid, now, id, capacity);
        try {
            if (candidate) {
                return update(uid, {{"action", "join"}, {"roomId", candidate->id}, {"version", candidate->version},
                                    {"args", {{"avatarId", avatar}}}});
            }
            return update(uid, {{"action", "create"},
                {"args", {{"dungeonId", id}, {"avatarId", avatar}, {"public", true}}}}, capacity);
        } catch (const storage::Conflict&) {
            // A different node changed the lobby between inspection and commit.
        } catch (const Error& error) {
            if (std::string_view(error.what()) != "ROOM_EXPIRED") throw;
        }
    }
    throw storage::Conflict("Lobby changed repeatedly");
}

Json Rooms::update(std::int32_t uid, const Json& command, std::int32_t match_capacity) {
    const auto now = checked_time(clock_);
    const auto action = text(command.at("action"), 24);
    const bool quick = action == "quickOpen";
    if (action == "create" || quick) fields(command, {"action", "args"});
    else fields(command, {"action", "args", "roomId", "version"});
    const auto& args = command.at("args");
    if (!args.is_object()) throw Error("INVALID_FIELDS");
    Room room;
    std::int32_t responding_to = 0;
    std::vector<Player> snapshots;
    bool settle = false;
    auto& state = room.state;
    if (action == "create" || quick) {
        if (quick) fields(args, {"dungeonId"});
        else fields(args, {"dungeonId", "avatarId"}, {"public", "approval"});
        if ((args.contains("public") && !args.at("public").is_boolean()) ||
            (args.contains("approval") && !args.at("approval").is_boolean())) throw Error("INVALID_FIELDS");
        if (args.value("approval", false) && !args.value("public", false)) throw Error("APPROVAL_REQUIRED");
        if (store_.current(uid, now)) throw Error("ALREADY_IN_ROOM");
        if (args.value("public", false) && store_.cooldown(uid, now)) throw Error("PUBLIC_MATCH_COOLDOWN");
        std::optional<Player> owner;
        if (quick) {
            owner = players_.get(uid);
            if (!section(owner->state, "world").contains("activeAvatarId")) throw Error("AVATAR_NOT_OWNED");
        }
        const auto avatar = quick ? positive(owner->state.at("world").at("activeAvatarId"))
                                  : positive(args.at("avatarId"));
        state = {{"hostUid", uid}, {"dungeonId", positive(args.at("dungeonId"))},
                 {"phase", "lobby"}, {"public", args.value("public", false)}, {"attempt", 0},
                 {"members", Json::array({member(uid, avatar)})}, {"messages", Json::array()},
                 {"invites", Json::array()}};
        if (args.value("approval", false)) state["approval"] = true;
        if (quick) {
            // Publish one private room already in combat. A solo start must
            // never add a guest, bypass a party gate, or leave an empty lobby.
            state.at("members").front()["ready"] = true;
            begin(state, snapshots, now);
            if (owner->version != snapshots.front().version) throw storage::Conflict("Active avatar changed");
        } else snapshots.push_back(inspect(uid, avatar, state, now));
    } else {
        const auto id = number(command.at("roomId"), 1, max_revision);
        const auto expected = number(command.at("version"), 1, max_revision);
        auto existing = store_.load(id, now);
        if (!existing) throw Error("ROOM_EXPIRED");
        room = std::move(*existing);
        auto& members = state.at("members");
        auto& invites = state.at("invites");
        auto self = seat(members, uid);
        const bool approval = state.value("approval", false);
        const bool application = action == "apply" || action == "withdraw";
        if (action == "join") {
            if ((!state.at("public").get<bool>() || approval) && !invited(state, uid))
                throw Error("INVITATION_REQUIRED");
        } else if (application) {
            if (!approval || !state.at("public").get<bool>()) throw Error("APPROVAL_REQUIRED");
            require_phase(state, "lobby");
            if (action == "apply") {
                fields(args, {"targetUid"});
                if (positive(args.at("targetUid")) != state.at("hostUid")) throw Error("APPROVAL_REQUIRED");
                if (self != members.end() || store_.current(uid, now)) throw Error("ALREADY_IN_ROOM");
                if (invited(state, uid)) throw Error("ALREADY_INVITED");
                for (const auto& other : members)
                    if (!store_.can_share(uid, positive(other.at("uid")))) throw Error("ACCOUNT_UNAVAILABLE");
            } else fields(args, {});
        } else if (self == members.end()) throw Error("NOT_IN_ROOM");
        if (room.version != expected) throw storage::Conflict("Stale room version");
        if (now < number(state.at("updatedAt"), 0, 253402300799)) throw Error("CLOCK_ROLLBACK");
        check_run_format(state);

        if ((action == "apply" || action == "join") && state.at("public").get<bool>() &&
            store_.cooldown(uid, now)) throw Error("PUBLIC_MATCH_COOLDOWN");
        if (application) {
            if (action == "apply") {
                const auto& def = definition(positive(state.at("dungeonId")));
                if (members.size() >= def.at("maxPlayers").get<std::size_t>()) throw Error("DUNGEON_FULL");
                const auto owner = players_.get(uid);
                const auto& world = section(owner.state, "world");
                if (!world.contains("activeAvatarId")) throw Error("AVATAR_NOT_OWNED");
                inspect(uid, positive(world.at("activeAvatarId")), state, now);
            }
            using storage::ApplicationResult;
            switch (store_.apply(room, uid, now, action == "withdraw")) {
                case ApplicationResult::pending: throw Error("APPLICATION_PENDING");
                case ApplicationResult::cooldown: throw Error("APPLICATION_COOLDOWN");
                case ApplicationResult::missing: throw Error("APPLICATION_NOT_FOUND");
                case ApplicationResult::limited: throw Error("APPLICATION_LIMIT");
                case ApplicationResult::saved: break;
            }
            auto response = view(uid);
            response["applicationVersion"] = room.version;
            return response;
        } else if (action == "join") {
            require_phase(state, "lobby");
            fields(args, {"avatarId"});
            if (self != members.end() || store_.current(uid, now)) throw Error("ALREADY_IN_ROOM");
            const auto& def = definition(positive(state.at("dungeonId")));
            if (members.size() >= def.at("maxPlayers").get<std::size_t>()) throw Error("DUNGEON_FULL");
            for (const auto& other : members)
                if (!store_.can_share(uid, positive(other.at("uid")))) throw Error("ACCOUNT_UNAVAILABLE");
            const auto avatar = positive(args.at("avatarId"));
            snapshots.push_back(inspect(uid, avatar, state, now));
            members.push_back(member(uid, avatar));
            invites.erase(std::remove(invites.begin(), invites.end(), uid), invites.end());
            // Prior lobby chat is not part of a new member's invitation.
            state.at("messages").clear();
        } else if (action == "invite" || action == "cancelInvite" || action == "respond") {
            require_host(state, uid);
            require_phase(state, "lobby");
            if (action == "respond") {
                fields(args, {"uid", "accept"});
                if (!args.at("accept").is_boolean()) throw Error("INVALID_FIELDS");
                if (!approval) throw Error("APPROVAL_REQUIRED");
                responding_to = positive(args.at("uid"));
                if (store_.applications(room, now, responding_to).empty()) throw Error("APPLICATION_NOT_FOUND");
                if (args.at("accept") == true) {
                    const auto& def = definition(positive(state.at("dungeonId")));
                    if (members.size() >= def.at("maxPlayers").get<std::size_t>()) throw Error("DUNGEON_FULL");
                }
            } else fields(args, {"uid"});
            const auto peer = positive(args.at("uid"));
            if (action == "invite" || (action == "respond" && args.at("accept") == true)) {
                if (invites.size() >= 16) throw Error("INVITATION_LIMIT");
                if (seat(members, peer) != members.end() || invited(state, peer)) throw Error("ALREADY_INVITED");
                for (const auto& other : members)
                    if (!store_.can_share(peer, positive(other.at("uid")))) throw Error("ACCOUNT_UNAVAILABLE");
                if (!store_.can_share(uid, peer)) throw Error("ACCOUNT_UNAVAILABLE");
                invites.push_back(peer);
            } else if (action == "cancelInvite") {
                if (!invited(state, peer)) throw Error("NOT_INVITED");
                invites.erase(std::remove(invites.begin(), invites.end(), peer), invites.end());
            }
        } else if (action == "leave") {
            fields(args, {});
            remove_member(state, uid);
        } else if (action == "kick") {
            require_host(state, uid);
            fields(args, {"uid"});
            if (state.at("phase") == "active") throw Error("INVALID_ROOM_PHASE");
            const auto peer = positive(args.at("uid"));
            if (peer == uid) throw Error("SELF_TARGET");
            remove_member(state, peer);
        } else if (action == "ready") {
            fields(args, {"ready"}, {"avatarId"});
            require_phase(state, "lobby");
            const auto avatar = positive(args.value("avatarId", self->at("avatarId")));
            if (args.at("ready").get<bool>() || args.contains("avatarId"))
                snapshots.push_back(inspect(uid, avatar, state, now));
            self->at("avatarId") = avatar;
            self->at("ready") = args.at("ready");
        } else if (action == "start") {
            fields(args, {});
            require_phase(state, "lobby");
            require_host(state, uid);
            begin(state, snapshots, now);
        } else if (action == "align" || action == "resolve") {
            raid::submit(state, uid, action, args, now);
        } else if (section(state, "raid").contains("prompt") && action != "chat") {
            // Leave is handled above. No turn, revive or handoff may change
            // the participating roster while the team's answers are pending.
            throw Error("RAID_PENDING");
        } else if (action == "callRescue") {
            fields(args, {});
            const bool defeated = state.at("phase") == "defeat" && state.contains("rescueUntil");
            if (!defeated) require_phase(state, "active");
            if (defeated && now >= number(state.at("rescueUntil"), 1, 253402300799)) throw Error("RESCUE_EXPIRED");
            const auto& team = state.at("fight").at("members");
            const auto fighter = std::ranges::find_if(team, [&](const auto& m) { return m.at("avatarId") == uid; });
            if (fighter == team.end() || fighter->at("hp") != 0) throw Error("PLAYER_NOT_DOWN");
            if (self->contains("rescueRequestedAt")) throw Error("RESCUE_ALREADY_REQUESTED");
            const bool revive = self->value("reviveBound", false) && self->value("revivesLeft", 0) > 0;
            const bool team_help = !defeated && state.contains("coop") &&
                                   state.at("coop").contains("startedBy") && state.at("coop").at("rescuesLeft") > 0;
            if (!revive && !team_help) throw Error("RESCUE_UNAVAILABLE");
            (*self)["rescueRequestedAt"] = now;
        } else if (action == "startCoop" || action == "handoff" || action == "rescue") {
            dungeons::cooperate(state, uid, action, args, now);
        } else if (action == "relay" || action == "bindRevive" || action == "revive") {
            const bool reopening = state.at("phase") == "defeat";
            dungeons::checkpoint(state, uid, action, args, now);
            if (reopening) {
                // A concurrent solo activity can claim a member as the rescue
                // window expires. Recheck the entire roster at publication.
                for (const auto& entry : members) {
                    snapshots.push_back(players_.get(positive(entry.at("uid"))));
                    require_free_player(snapshots.back());
                }
            }
        } else if (action == "turn" || action == "skip") {
            settle = turn(room, uid, args, action == "skip", snapshots, now);
        } else if (action == "restart") {
            fields(args, {});
            require_host(state, uid);
            if (state.at("phase") == "active" || state.at("phase") == "lobby") throw Error("INVALID_ROOM_PHASE");
            (void)definition(positive(state.at("dungeonId")));
            state["phase"] = "lobby";
            state.erase("fight");
            state.erase("definition");
            dungeons::reset_run(state);
            for (auto& m : members) m.at("ready") = false;
        } else if (action == "chat") {
            fields(args, {"text"});
            auto& messages = state.at("messages");
            auto body = text(args.at("text"), 160);
            const auto recent = std::count_if(messages.begin(), messages.end(), [&](const auto& msg) {
                return msg.at("uid") == uid && number(msg.at("sentAt"), 0, 253402300799) > now - 5;
            });
            if (recent >= 3) throw Error("CHAT_RATE_LIMIT");
            if (messages.size() >= 32) messages.erase(messages.begin());
            messages.push_back({{"uid", uid}, {"text", std::move(body)}, {"sentAt", now}});
        } else throw Error("UNKNOWN_ROOM_ACTION");
    }
    state["updatedAt"] = now;
    if (state.contains("stageIndex")) state.at("fight")["roomRulesVersion"] = run_format(state);
    check_run_format(state);
    room.expires = now + lifetime;
    store_.publish(room, uid, now, snapshots, settle, match_capacity, responding_to);
    if (action == "leave") return {{"room", nullptr}, {"lobbies", Json::array()}};
    return {{"room", describe(room, uid, now)}, {"lobbies", Json::array()}};
}
} // namespace io::xiaohua::domain
