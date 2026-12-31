#include "progress.hpp"
#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/domain/world.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <set>

namespace io::xiaohua::migration::detail {
namespace {

template<std::size_t N>
Id enumeration(const Json& value, const std::array<std::string_view, N>& names) {
    if (!value.is_string()) return integer(value, 0, static_cast<Id>(N - 1));
    const auto found = std::find(names.begin(), names.end(), value.get_ref<const std::string&>());
    check(found != names.end(), "INVALID_PROGRESS_STATUS");
    return static_cast<Id>(found - names.begin());
}

const Json& section(const Json& data, const char* key) {
    static const auto empty = Json::object();
    return data.contains(key) ? data.at(key) : empty;
}

std::int64_t current_time() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

// The parent starts in NONE even before acceptance. A child built by
// GameQuest.start is independent evidence of an active quest. Never use its
// partial counters or infer that a different branch has been completed.
Id active_since(const Json& row, ChildIds& seen) {
    if (!row.contains("childQuests")) return 0;
    const auto& children = row.at("childQuests");
    check(children.is_object(), "INVALID_CHILD_QUEST");
    const auto owner = integer(row.at("ownerUid"), 1);
    const auto parent = integer(row.at("parentQuestId"), 1);
    const auto now = current_time();
    constexpr std::array<std::string_view, 5> names{
        "QUEST_STATE_NONE", "QUEST_STATE_UNSTARTED", "QUEST_STATE_UNFINISHED",
        "QUEST_STATE_FINISHED", "QUEST_STATE_FAILED"};
    Id earliest = 0;
    for (const auto& [key, child] : children.items()) {
        const auto id = domain::identifier(key);
        check(integer(child.at("subQuestId"), 1) == id && integer(child.at("mainQuestId"), 1) == parent,
              "CHILD_QUEST_ID_MISMATCH");
        check(seen.size() < 1'000'000, "INPUT_LIMIT");
        check(seen.emplace(owner, id).second, "DUPLICATE_CHILD_QUEST");
        if (enumeration(child.at("state"), names) != 2) continue;
        const auto accepted = field(child, "acceptTime");
        check(!field(child, "finishTime") && accepted <= now, "INVALID_CHILD_QUEST_TIME");
        if (accepted && (!earliest || accepted < earliest)) earliest = accepted;
    }
    return earliest;
}

bool satisfied(const Json& definition, const char* field_name, const Json& completed) {
    if (!definition.contains(field_name)) return true;
    return std::ranges::all_of(definition.at(field_name), [&](const Json& id) {
        const auto item = completed.find(std::to_string(domain::positive(id)));
        return item != completed.end() && item->contains("completedAt");
    });
}

Mapping mapping(const Json& map, const Json& world, const char* section_name) {
    Mapping result;
    std::set<Id> used;
    if (!map.contains(section_name)) return result;
    const auto& mappings = map.at(section_name);
    check(mappings.is_object() && !mappings.empty(), "INVALID_PROGRESS_MAP");
    for (const auto& [old_id, target] : mappings.items()) {
        const auto id = domain::positive(target);
        check(section(world, section_name).contains(std::to_string(id)), "UNKNOWN_PROGRESS_TARGET");
        check(used.insert(id).second, "DUPLICATE_PROGRESS_TARGET");
        result.emplace(domain::identifier(old_id), id);
    }
    return result;
}

// A group can be earned retroactively in world::apply. Never infer the Java
// goal ID from the target group ID or regenerate an old group's rewards.
void groups(const Json& row, Json& world, const Json& rules, const Mapping& ids, ProgressCounts& counts) {
    std::set<Id> taken;
    if (row.contains("takenGoalRewardIdList")) {
        const auto& saved = row.at("takenGoalRewardIdList");
        check(saved.is_array(), "INVALID_GROUP_HISTORY");
        for (const auto& value : saved) {
            const auto old = integer(value, 1);
            check(taken.emplace(old).second, "DUPLICATE_GROUP_CLAIM");
            if (!ids.contains(old)) ++counts.unmapped_groups;
        }
    } else {
        check(ids.empty(), "MISSING_GROUP_HISTORY");
    }
    for (const auto& [old, id] : ids) {
        const auto key = std::to_string(id);
        const auto& group = rules.at("world").at("achievementGroups").at(key);
        const bool complete = satisfied(group, "requires", section(world, "achievements"));
        check(!complete || taken.contains(old), "PENDING_GROUP_REWARD");
        if (!taken.contains(old)) continue;
        // Revoked achievements do not invalidate the recorded group claim.
        auto& entry = world["achievementGroups"][key];
        entry["claimedAt"] = 0;
        if (complete) entry["completedAt"] = 0;
        ++counts.groups;
    }
}

void achievement(const Json& source, Json& world, const Json& rules, Id id, ProgressCounts& counts) {
    constexpr std::array<std::string_view, 4> names{
        "Status_INVALID", "Status_UNFINISHED", "Status_FINISHED", "Status_REWARD_TAKEN"};
    const auto status = enumeration(source.at("status"), names);
    const auto total = integer(source.at("totalProgress"), 1);
    const auto current = integer(source.at("curProgress"));
    const auto finished = field(source, "finishTimestampSec");
    check(finished <= current_time(), "INVALID_ACHIEVEMENT_TIME");
    const bool complete = status == 2 || status == 3;
    check(status != 0 && complete == (current >= total) && (complete || !finished), "INVALID_ACHIEVEMENT_STATE");
    const bool known = source.contains("rewardClaimed");
    check(!known || source.at("rewardClaimed").is_boolean(), "INVALID_REWARD_HISTORY");
    // Achievements.isRewardLeft treats Status_FINISHED without a durable
    // claim as redeemable. The legacy REWARD_TAKEN enum is itself evidence.
    const bool claimed = status == 3 || source.value("rewardClaimed", false);
    check(!complete || claimed, "PENDING_ACHIEVEMENT_REWARD");
    if (!current && known && !claimed) { ++counts.untouched; return; }

    const auto key = std::to_string(id);
    const auto target = domain::positive(rules.at("world").at("achievements").at(key).at("target"));
    check(complete || !current || total == target, "PROGRESS_TARGET_MISMATCH");
    auto& entry = world["achievements"][key];
    entry = {{"progress", complete ? target : current}, {"target", target}, {"startedAt", 0}};
    if (complete) {
        entry["completedAt"] = finished;
        entry["claimedAt"] = 0;
        ++counts.completed;
    } else {
        // A revoked achievement stays unfinished, including in snapshots.
        // The native completion path consumes this marker instead of paying.
        if (claimed || !known) {
            entry["rewardSuppressed"] = true;
            if (claimed) ++counts.revoked;
            else ++counts.unknown;
        }
        ++counts.partial;
    }
}
} // namespace

ProgressMap progress_map(const Json& input, const Json& rules) {
    check(input.is_object() && (input.contains("quests") || input.contains("achievements")), "INVALID_PROGRESS_MAP");
    for (const auto& key : input.items())
        check(key.key() == "quests" || key.key() == "achievements" || key.key() == "achievementGroups",
              "INVALID_PROGRESS_MAP");
    check(rules.contains("world"), "MISSING_PROGRESS_RULES");
    try { domain::world::validate(rules); }
    catch (const domain::Error&) { throw Failure{"INVALID_PROGRESS_RULES"}; }
    const auto& world = rules.at("world");
    ProgressMap result{mapping(input, world, "quests"), mapping(input, world, "achievements"),
                       mapping(input, world, "achievementGroups")};
    // Every group touched by a mapped achievement requires an explicit
    // mapping. Other groups belong to the new server and remain untouched.
    std::set<Id> mapped, groups;
    for (const auto& [old, id] : result.achievements) mapped.insert(id);
    for (const auto& [old, id] : result.groups) groups.insert(id);
    for (const auto& [key, group] : section(world, "achievementGroups").items()) {
        const bool affected = std::ranges::any_of(group.at("requires"), [&](const Json& value) {
            return mapped.contains(domain::positive(value));
        });
        check(affected == groups.contains(domain::identifier(key)), "PROGRESS_GROUP_MAP_MISMATCH");
    }
    return result;
}

void quest(const Json& row, std::size_t line, const Mapping& ids, Quests& goals, ChildIds& seen,
           const Json& rules, ProgressCounts& counts) {
    const auto mapped = ids.find(integer(row.at("parentQuestId"), 1));
    if (mapped == ids.end()) { ++counts.unmapped_quests; return; }
    constexpr std::array<std::string_view, 4> names{
        "PARENT_QUEST_STATE_NONE", "PARENT_QUEST_STATE_FINISHED",
        "PARENT_QUEST_STATE_FAILED", "PARENT_QUEST_STATE_CANCELED"};
    const auto state = enumeration(row.at("state"), names);
    const bool finished = state == 1;
    check(row.contains("isFinished") && row.at("isFinished").is_boolean() && row.at("isFinished") == finished,
          "INVALID_QUEST_STATE");
    const auto receipt = row.find("completionRewardGranted");
    const bool known = receipt != row.end() && !receipt->is_null();
    check(!known || receipt->is_boolean(), "INVALID_REWARD_HISTORY");
    if (!finished) {
        check(!known || !receipt->get<bool>(), "INVALID_QUEST_STATE");
        const auto accepted = !state && known ? active_since(row, seen) : 0;
        if (!accepted) ++counts.unfinished_quests;
        else if (section(rules, "objectives").contains(std::to_string(mapped->second))) {
            // Accepting in the native world also freezes a staged objective
            // definition. Leave that initialization to the normal accept path.
            ++counts.objective_quests;
        } else {
            goals.emplace(mapped->second, Quest{line, accepted});
            ++counts.accepted_quests;
        }
        return;
    }
    check(!known || receipt->get<bool>(), "PENDING_QUEST_REWARD");
    if (!known) ++counts.unknown_quests;
    goals.emplace(mapped->second, Quest{line, 0});
    ++counts.completed_quests;
}

void project_quests(Json& world, const Json& rules, const Quests& goals, std::size_t& line) {
    for (const auto& [id, quest] : goals) {
        line = quest.line;
        const auto key = std::to_string(id);
        const auto& definition = rules.at("world").at("quests").at(key);
        if (definition.contains("requires")) {
            for (const auto& dep : definition.at("requires")) {
                auto required = goals.find(domain::positive(dep));
                check(required != goals.end() && !required->second.accepted_at, "PROGRESS_PREREQUISITE_MISSING");
            }
        }
        const auto target = domain::positive(definition.at("target"));
        if (quest.accepted_at) {
            world["quests"][key] = {{"target", target}, {"progress", 0}, {"startedAt", quest.accepted_at}};
        } else {
            world["quests"][key] = {{"target", target}, {"progress", target}, {"startedAt", 0},
                                    {"completedAt", 0}, {"claimedAt", 0}};
        }
    }
}

void achievements(const Json& row, Json& world, const Json& rules, const ProgressMap& ids, ProgressCounts& counts) {
    ++counts.documents;
    const auto& list = row.at("achievementList");
    check(list.is_object(), "INVALID_ACHIEVEMENT_LIST");
    for (const auto& [key, entry] : list.items()) {
        const auto old = domain::identifier(key);
        check(integer(entry.at("id"), 1) == old, "ACHIEVEMENT_ID_MISMATCH");
        const auto mapped = ids.achievements.find(old);
        if (mapped == ids.achievements.end()) { ++counts.unmapped; continue; }
        achievement(entry, world, rules, mapped->second, counts);
    }
    const auto& saved = section(world, "achievements");
    for (const auto& [key, entry] : saved.items()) {
        if (entry.at("progress") == 0) continue; // only a claim guard, conveys no progress
        const auto& definition = rules.at("world").at("achievements").at(key);
        check(satisfied(definition, "requires", saved) &&
              satisfied(definition, "requiresQuests", section(world, "quests")), "PROGRESS_PREREQUISITE_MISSING");
    }
    groups(row, world, rules, ids.groups, counts);
}

void ProgressCounts::append(Json& report) const {
    auto& totals = report.at("counts");
    auto& skipped = report.at("skipped");
    auto& excluded = report.at("excludedCategories");
    if (quests) {
        excluded.erase(std::find(excluded.begin(), excluded.end(), "quests"));
        excluded.push_back("childQuests");
        totals["quests"] = completed_quests;
        totals["acceptedQuests"] = accepted_quests;
        skipped["objectiveQuests"] = objective_quests;
        totals["unknownQuestHistories"] = unknown_quests;
        skipped["unmappedQuests"] = unmapped_quests;
        skipped["unfinishedQuests"] = unfinished_quests;
    }
    if (achievements) {
        excluded.erase(std::find(excluded.begin(), excluded.end(), "achievements"));
        totals["achievementDocuments"] = documents;
        totals["achievements"] = completed;
        totals["partialAchievements"] = partial;
        totals["revokedAchievements"] = revoked;
        totals["unknownAchievementHistories"] = unknown;
        totals["achievementGroupClaims"] = groups;
        skipped["unmappedAchievements"] = unmapped;
        skipped["untouchedAchievements"] = untouched;
        skipped["unmappedGroupClaims"] = unmapped_groups;
    }
}
} // namespace io::xiaohua::migration::detail

namespace io::xiaohua::migration {
std::optional<std::string> progress_map_error(const nlohmann::json& mapping, const nlohmann::json& rules) {
    try { detail::progress_map(mapping, rules); }
    catch (const detail::Failure& failure) { return failure.code; }
    catch (const domain::Error&) { return "INVALID_VALUE"; }
    catch (const nlohmann::json::exception&) { return "INVALID_RECORD"; }
    return std::nullopt;
}
} // namespace io::xiaohua::migration
