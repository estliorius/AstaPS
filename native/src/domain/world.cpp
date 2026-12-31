#include <io/xiaohua/domain/world.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <vector>

namespace io::xiaohua::domain::world {
namespace {

constexpr std::size_t max_goals = 8192;
constexpr std::size_t max_scenes = 128;
constexpr std::size_t max_points = 4096;
constexpr std::size_t max_world_points = 16384;
constexpr std::size_t max_avatars = 1024;
constexpr int max_teams = 20;
constexpr int team_size = 4;
using Keys = std::initializer_list<std::string_view>;

void fields(const Json& object, Keys allowed) {
    if (!object.is_object()) throw Error("INVALID_WORLD_RULES");
    for (const auto& [field, value] : object.items()) {
        if (std::find(allowed.begin(), allowed.end(), field) == allowed.end())
            throw Error("UNKNOWN_WORLD_FIELD");
    }
}

void arguments(const Json& args, Keys required) {
    if (!args.is_object() || args.size() != required.size() ||
        !std::all_of(required.begin(), required.end(), [&](auto key) { return args.contains(key); }))
        throw Error("INVALID_ARGUMENTS");
}

const Json& section(const Json& object, std::string_view key) {
    static const auto empty = Json::object();
    auto it = object.find(key);
    if (it == object.end()) return empty;
    if (!it->is_object()) throw Error("INVALID_WORLD_RULES");
    return *it;
}

Json& records(Json& parent, const std::string& key) {
    if (!parent.is_object()) throw Error("INVALID_WORLD_STATE");
    if (!parent.contains(key)) parent[key] = Json::object();
    auto& result = parent.at(key);
    if (!result.is_object()) throw Error("INVALID_WORLD_STATE");
    return result;
}

void validate_rewards(const Json& definition, const Json& rules) {
    if (!definition.contains("rewards")) return;
    economy::validate_bundle(section(definition, "rewards"), rules, true);
}

std::set<std::string> prerequisites(const Json& definition, std::string_view key, const Json& goals) {
    std::set<std::string> result;
    if (!definition.contains(key)) return result;
    const auto& list = definition.at(key);
    if (!list.is_array() || list.size() > 16) throw Error("INVALID_PREREQUISITES");
    for (const auto& value : list) {
        auto id = std::to_string(positive(value));
        if (!goals.contains(id) || !result.insert(id).second) throw Error("INVALID_PREREQUISITES");
    }
    return result;
}

void validate_goals(const Json& goals, const Json& rules, const Json* quests = nullptr) {
    if (goals.size() > max_goals) throw Error("TOO_MANY_GOALS");
    std::map<std::string, std::vector<std::string>> successors;
    std::map<std::string, std::size_t> remaining;
    std::vector<std::string> ready;
    for (const auto& [id, goal] : goals.items()) {
        identifier(id);
        if (quests) {
            fields(goal, {"target", "requires", "rewards", "requiresQuests", "title", "text"});
            prerequisites(goal, "requiresQuests", *quests);
        } else {
            fields(goal, {"target", "requires", "rewards", "title", "text"});
        }
        if (!goal.contains("target")) throw Error("MISSING_TARGET");
        if (goal.contains("title")) text(goal.at("title"), 48);
        if (goal.contains("text")) text(goal.at("text"), 240);
        positive(goal.at("target"));
        validate_rewards(goal, rules);
        const auto deps = prerequisites(goal, "requires", goals);
        for (const auto& dep : deps) successors[dep].push_back(id);
        remaining[id] = deps.size();
        if (deps.empty()) ready.push_back(id);
    }
    // An iterative topological sort also handles long dependency chains.
    for (std::size_t i = 0; i < ready.size(); ++i) {
        for (const auto& child : successors[ready[i]]) {
            if (--remaining.at(child) == 0) ready.push_back(child);
        }
    }
    if (ready.size() != goals.size()) throw Error("CYCLIC_PREREQUISITES");
}

void check_completed(const Json& definition, std::string_view key, const Json& records) {
    if (!definition.contains(key)) return;
    for (const auto& required : definition.at(key)) {
        const auto found = records.find(std::to_string(positive(required)));
        if (found == records.end() || !found->contains("completedAt")) throw Error("PREREQUISITE_NOT_MET");
    }
}

// Freeze rewards when earned. Retrying after an inventory failure must not
// recreate a reward from a later version of the operator's rules.
void claim(Json& state, Json& entry, const Json& rules, std::int64_t now) {
    if (entry.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    if (!entry.contains("pendingRewards")) throw Error("REWARD_NOT_READY");
    economy::grant(state, entry.at("pendingRewards"), rules);
    entry.erase("pendingRewards");
    entry["claimedAt"] = now;
}

// Discovery is limited to the authoritative position of a matching scripted
// scene. Legacy world locations and map marks are never a position source.
void check_scene_access(const Json& state, const Json& rules, const std::string& key,
                        const Json& point, bool discover, std::int64_t now) {
    const auto& scripts = section(rules, "scenes");
    if (!scripts.contains(key)) {
        if (discover) throw Error("NO_ACTIVE_SCENE");
        return;
    }
    const auto& script = scripts.at(key);
    const auto& record = section(state, "scene");
    const bool current = record.contains("sceneId") && positive(record.at("sceneId")) == identifier(key);
    if (discover && !current) throw Error("NO_ACTIVE_SCENE");
    if (script.value("gateOnly", false) && !current) throw Error("GATE_REQUIRED");
    if (script.contains("requiresFlags")) {
        const auto& flags = section(record, "flags");
        for (const auto& id : script.at("requiresFlags")) {
            const auto found = flags.find(std::to_string(positive(id)));
            if (found == flags.end() || *found != true) throw Error("SCENE_LOCKED");
        }
    }
    if (!discover) return;

    if (!record.contains("lastAt") || !record.contains("position")) throw Error("INVALID_SCENE_STATE");
    if (number(record.at("lastAt"), 0, 253402300799) > now) throw Error("CLOCK_ROLLBACK");
    const auto& pos = record.at("position");
    if (!pos.is_array() || pos.size() != 3) throw Error("INVALID_POSITION");
    const auto radius = number(script.at("radius"), 1, 1'000'000);
    double distance = 0, player_radius = 0, point_radius = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const double origin = static_cast<double>(number(script.at("spawn").at(i), -1'000'000, 1'000'000));
        const double player = static_cast<double>(number(pos.at(i), -1'000'000, 1'000'000));
        const double target = point.at("position").at(i).get<double>();
        if (!std::isfinite(target)) throw Error("INVALID_POSITION");
        distance += (target - player) * (target - player);
        player_radius += (player - origin) * (player - origin);
        point_radius += (target - origin) * (target - origin);
    }
    if (player_radius > radius * radius || point_radius > radius * radius) throw Error("OUTSIDE_SCENE");
    if (distance > 4) throw Error("WAYPOINT_TOO_FAR");
}

void waypoint(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    arguments(args, {"sceneId", "pointId"});
    const auto scene_id = positive(args.at("sceneId"));
    const auto point_id = positive(args.at("pointId"));
    const auto scene_key = std::to_string(scene_id);
    const auto point_key = std::to_string(point_id);
    const auto& scenes = section(section(rules, "world"), "scenes");
    if (!scenes.contains(scene_key)) throw Error("UNKNOWN_SCENE");
    const auto& points = scenes.at(scene_key).at("points");
    if (!points.contains(point_key)) throw Error("UNKNOWN_WAYPOINT");
    const auto& point = points.at(point_key);
    if (action == "waypoint.discover" || action == "waypoint.teleport")
        check_scene_access(state, rules, scene_key, point, action == "waypoint.discover", now);

    auto& world = records(state, "world");
    auto& visited = records(world, "scenes");
    if (!visited.contains(scene_key) && visited.size() >= max_scenes) throw Error("TOO_MANY_SCENES");
    auto& scene = records(visited, scene_key);
    auto& unlocked = records(scene, "points");
    if (action == "waypoint.claim") {
        if (!unlocked.contains(point_key)) throw Error("WAYPOINT_LOCKED");
        claim(state, unlocked.at(point_key), rules, now);
        return;
    }
    if (point.value("locked", false)) throw Error("WAYPOINT_LOCKED");
    check_completed(point, "requiresQuests", section(world, "quests"));

    if (action == "waypoint.teleport") {
        if (!unlocked.contains(point_key)) throw Error("WAYPOINT_LOCKED");
        world["location"] = {{"sceneId", scene_id}, {"pointId", point_id}, {"position", point.at("position")}};
        return;
    }
    if (unlocked.contains(point_key)) return;
    if (unlocked.size() >= max_points) throw Error("TOO_MANY_WAYPOINTS");
    auto& entry = records(unlocked, point_key);
    entry["unlockedAt"] = now;
    // An operator may have retired points since the previous visit.
    std::size_t count = 0;
    for (const auto& [id, ignored] : unlocked.items()) count += points.contains(id);
    scene["exploration"] = {{"unlocked", count}, {"total", points.size()},
                            {"basisPoints", count * 10000 / points.size()}};
    const auto& rewards = section(point, "rewards");
    if (rewards.empty()) return;
    entry["pendingRewards"] = rewards;
    try {
        claim(state, entry, rules, now);
    } catch (const Error& error) {
        // As in PlayerProgressManager, inventory pressure must not undo discovery.
        const std::string_view code = error.what();
        if (code != "INVENTORY_FULL" && code != "STACK_LIMIT") throw;
    }
}

void complete_groups(Json& world, const Json& rules, std::int64_t now) {
    const auto& groups = section(section(rules, "world"), "achievementGroups");
    const auto& progress = section(world, "achievements");
    for (const auto& [key, group] : groups.items()) {
        if (section(world, "achievementGroups").contains(key)) continue;
        if (!std::ranges::all_of(group.at("requires"), [&](const auto& id) {
                return section(progress, std::to_string(positive(id))).contains("completedAt");
            })) continue;
        auto& earned = records(world, "achievementGroups");
        if (earned.size() >= max_goals) throw Error("TOO_MANY_GOALS");
        earned[key] = {{"completedAt", now}, {"pendingRewards", group.at("rewards")}};
    }
}

void claim_group(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    arguments(args, {"groupId"});
    const auto key = std::to_string(positive(args.at("groupId")));
    auto& world = records(state, "world");
    // Also handle imported saves whose achievements predate group support.
    complete_groups(world, rules, now);
    if (!section(world, "achievementGroups").contains(key)) throw Error("REWARD_NOT_READY");
    claim(state, world.at("achievementGroups").at(key), rules, now);
}

void goal(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    const bool quest = action.starts_with("quest.");
    const bool progress = action.ends_with(".progress");
    const auto group = quest ? "quests" : "achievements";
    const auto id_field = quest ? "questId" : "achievementId";
    if (progress) arguments(args, {id_field, "progress"});
    else arguments(args, {id_field});
    const auto key = std::to_string(positive(args.at(id_field)));
    const auto& goals = section(section(rules, "world"), group);
    if (!goals.contains(key)) throw Error(quest ? "UNKNOWN_QUEST" : "UNKNOWN_ACHIEVEMENT");
    const auto& definition = goals.at(key);
    auto& world = records(state, "world");
    auto& entries = records(world, group);
    if (action.ends_with(".claim")) {
        if (!entries.contains(key) || !entries.at(key).contains("completedAt")) throw Error("REWARD_NOT_READY");
        claim(state, entries.at(key), rules, now);
        return;
    }

    check_completed(definition, "requires", entries);
    check_completed(definition, "requiresQuests", section(world, "quests"));
    if (!entries.contains(key)) {
        if (quest && progress) throw Error("QUEST_NOT_ACCEPTED");
        if (entries.size() >= max_goals) throw Error("TOO_MANY_GOALS");
        entries[key] = {{"progress", 0}, {"target", definition.at("target")}, {"startedAt", now}};
    }
    if (!progress) return; // Accepting a quest again never resets it.
    auto& entry = entries.at(key);
    const auto target = positive(entry.at("target"));
    const auto current = std::min(positive(args.at("progress")), target);
    // Absolute counters make duplicates and delayed deliveries harmless.
    if (entry.contains("completedAt") || current <= number(entry.at("progress"))) return;
    entry["progress"] = current;
    if (current == target) {
        entry["completedAt"] = now;
        // Some imported, unfinished achievements have no reliable legacy
        // claim history. Preserve progress without reissuing a prior reward.
        if (entry.value("rewardSuppressed", false)) {
            entry.erase("rewardSuppressed");
            entry["claimedAt"] = 0;
        } else entry["pendingRewards"] = section(definition, "rewards");
        if (!quest) complete_groups(world, rules, now);
    }
}

bool contains_avatar(const Json& members, const Json& avatar) {
    return std::find(members.begin(), members.end(), avatar) != members.end();
}

void move_team(Json& world, Json& teams, const Json& args) {
    arguments(args, {"sourceId", "targetId"});
    const auto source = number(args.at("sourceId"), 1, max_teams);
    const auto target = number(args.at("targetId"), 1, max_teams);
    if (!teams.contains(std::to_string(source)) || !teams.contains(std::to_string(target)))
        throw Error("UNKNOWN_TEAM");
    if (source == target) return;
    // Move between *populated IDs* in numeric order. Sparse IDs and the
    // identity of the current team must survive moves in either direction.
    std::vector<int> ids;
    for (int i = 1; i <= max_teams; ++i) {
        if (teams.contains(std::to_string(i))) ids.push_back(i);
    }
    auto order = ids;
    auto from = std::find(order.begin(), order.end(), source);
    auto to = std::find(order.begin(), order.end(), target);
    if (from < to) std::rotate(from, from + 1, to + 1);
    else std::rotate(to, from, from + 1);
    auto active = positive(world.at("activeTeamId"));
    Json updated = Json::object();
    for (std::size_t i = 0; i < ids.size(); ++i) {
        updated[std::to_string(ids[i])] = teams.at(std::to_string(order[i]));
        if (order[i] == active) world["activeTeamId"] = ids[i];
    }
    teams = std::move(updated);
}

void team(Json& state, std::string_view action, const Json& args, std::int64_t now) {
    auto& world = records(state, "world");
    auto& avatars = records(world, "avatars");
    auto& teams = records(world, "teams");
    if (action == "avatar.grant") {
        arguments(args, {"avatarId"});
        const auto avatar = positive(args.at("avatarId"));
        const auto key = std::to_string(avatar);
        if (avatars.contains(key)) return;
        if (avatars.size() >= max_avatars) throw Error("ROSTER_FULL");
        avatars[key] = {{"obtainedAt", now}};
        if (avatars.size() == 1) {
            teams["1"] = {{"avatarIds", Json::array({avatar})}};
            world["activeTeamId"] = 1;
            world["activeAvatarId"] = avatar;
        }
        return;
    }
    if (avatars.empty()) throw Error("EMPTY_ROSTER");
    if (action == "team.move") return move_team(world, teams, args);
    if (action == "team.add") {
        arguments(args, {});
        for (int i = 5; i <= max_teams; ++i) {
            auto key = std::to_string(i);
            if (teams.contains(key)) continue;
            teams[key] = {{"avatarIds", Json::array()}};
            return;
        }
        throw Error("TEAM_LIMIT");
    }
    if (action == "team.switch") {
        arguments(args, {"avatarId"});
        const auto avatar = positive(args.at("avatarId"));
        const auto key = std::to_string(positive(world.at("activeTeamId")));
        if (!contains_avatar(teams.at(key).at("avatarIds"), avatar)) throw Error("NOT_IN_ACTIVE_TEAM");
        world["activeAvatarId"] = avatar;
        return;
    }

    if (action == "team.set") arguments(args, {"teamId", "avatarIds"});
    else if (action == "team.rename") arguments(args, {"teamId", "name"});
    else arguments(args, {"teamId"});
    const auto team_id = number(args.at("teamId"), 1, max_teams);
    const auto key = std::to_string(team_id);
    if (action == "team.set") {
        const auto& members = args.at("avatarIds");
        if (!members.is_array() || members.empty() || members.size() > team_size)
            throw Error("INVALID_TEAM_SIZE");
        std::set<std::int32_t> unique;
        for (const auto& member : members) {
            const auto avatar = positive(member);
            if (!avatars.contains(std::to_string(avatar))) throw Error("AVATAR_NOT_OWNED");
            if (!unique.insert(avatar).second) throw Error("DUPLICATE_AVATAR");
        }
        records(teams, key)["avatarIds"] = members;
    } else {
        if (!teams.contains(key)) throw Error("UNKNOWN_TEAM");
        if (action == "team.remove") {
            if (team_id < 5) throw Error("DEFAULT_TEAM");
            if (world.at("activeTeamId") == team_id) throw Error("ACTIVE_TEAM");
            teams.erase(key);
            return;
        }
        if (action == "team.rename") {
            teams.at(key)["name"] = text(args.at("name"), 16);
            return;
        }
        if (teams.at(key).at("avatarIds").empty()) throw Error("EMPTY_TEAM");
        world["activeTeamId"] = team_id;
    }
    // Keep the current member through reorderings and switches where possible.
    const auto& members = teams.at(key).at("avatarIds");
    if (world.at("activeTeamId") == team_id && !contains_avatar(members, world.at("activeAvatarId")))
        world["activeAvatarId"] = members.front();
}

} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& world = section(rules, "world");
    fields(world, {"scenes", "quests", "achievements", "achievementGroups"});
    const auto& quests = section(world, "quests");
    validate_goals(quests, rules);
    const auto& achievements = section(world, "achievements");
    validate_goals(achievements, rules, &quests);
    const auto& groups = section(world, "achievementGroups");
    if (groups.size() > 256) throw Error("TOO_MANY_GOALS");
    for (const auto& [id, group] : groups.items()) {
        identifier(id);
        fields(group, {"name", "requires", "rewards"});
        if (!group.contains("name")) throw Error("MISSING_FIELD");
        text(group.at("name"), 64);
        if (prerequisites(group, "requires", achievements).empty()) throw Error("INVALID_PREREQUISITES");
        economy::validate_bundle(section(group, "rewards"), rules);
    }
    const auto& scenes = section(world, "scenes");
    if (scenes.size() > max_scenes) throw Error("TOO_MANY_SCENES");
    std::size_t total_points = 0;
    for (const auto& [scene_id, scene] : scenes.items()) {
        identifier(scene_id);
        fields(scene, {"points"});
        const auto& points = section(scene, "points");
        if (points.empty() || points.size() > max_points) throw Error("INVALID_WAYPOINT_COUNT");
        total_points += points.size();
        if (total_points > max_world_points) throw Error("TOO_MANY_WAYPOINTS");
        for (const auto& [id, point] : points.items()) {
            identifier(id);
            fields(point, {"position", "locked", "requiresQuests", "rewards"});
            if (point.contains("locked") && !point.at("locked").is_boolean()) throw Error("INVALID_LOCK");
            if (!point.contains("position")) throw Error("INVALID_POSITION");
            const auto& position = point.at("position");
            if (!position.is_array() || position.size() != 3) throw Error("INVALID_POSITION");
            for (const auto& value : position) {
                if (!value.is_number() || !std::isfinite(value.get<double>()) || std::abs(value.get<double>()) > 1e6)
                    throw Error("INVALID_POSITION");
            }
            prerequisites(point, "requiresQuests", quests);
            validate_rewards(point, rules);
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "world");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin) {
    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    if (!admin && (action == "waypoint.unlock" || action == "quest.progress" ||
                   action == "achievement.progress" || action == "avatar.grant"))
        throw Error("ADMIN_REQUIRED");

    if (action == "waypoint.unlock" || action == "waypoint.discover" ||
        action == "waypoint.teleport" || action == "waypoint.claim")
        waypoint(state, action, args, rules, now);
    else if (action == "achievement.group.claim") claim_group(state, args, rules, now);
    else if (action == "quest.accept" || action == "quest.progress" || action == "quest.claim" ||
             action == "achievement.progress" || action == "achievement.claim")
        goal(state, action, args, rules, now);
    else if (action == "avatar.grant" || action == "team.set" || action == "team.select" ||
             action == "team.rename" || action == "team.switch" || action == "team.move" ||
             action == "team.add" || action == "team.remove")
        team(state, action, args, now);
    else
        return false;
    return true;
}

} // namespace io::xiaohua::domain::world
