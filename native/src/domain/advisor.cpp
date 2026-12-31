#include <io/xiaohua/domain/advisor.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/training.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace io::xiaohua::domain::advisor {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_slots = 32;
constexpr int cap = static_cast<int>(gear::max_rank);

const Json& types(const Json& rules, const char* key) {
    return section(section(rules, key), "types");
}

Json stats(const Json& state, int avatar) {
    const auto member = combat::party_member(state, avatar, avatar);
    Json values = Json::object();
    for (auto field : {"maxHp", "attack", "defense", "gear"}) values[field] = member.at(field);
    const auto& growth = section(member, "growth");
    for (auto field : {"promotion", "refinement", "skills", "talents"}) values[field] = growth.value(field, 0);
    return values;
}

Json difference(const Json& before, const Json& after) {
    auto result = Json::object();
    for (const auto& [name, value] : before.items()) result[name] = number(after.at(name)) - number(value);
    return result;
}

struct Candidate {
    int id, level, promotion, refinement;
};

struct Slot {
    int current = 0;
    bool fixed = false;
    std::vector<Candidate> choices;
};
using Slots = std::map<int, Slot>;

Slots candidates(const Json& state, const Json& source, int avatar) {
    Slots groups;
    if (!state.contains("equipment")) return groups;
    const auto& avatars = section(section(state, "world"), "avatars");
    Json probe{{"equipment", state.at("equipment")}, {"world", {{"avatars", avatars}}}};
    equipment::check_state(probe);
    const auto& metadata = section(section(state, "gear"), "items");
    const auto& pending = section(section(state, "reclamation"), "pending");
    const auto& definitions = types(source, "equipment");
    for (const auto& [key, item] : state.at("equipment").at("items").items()) {
        const auto owner = number(item.at("avatarId"));
        if (owner && owner != avatar) continue;
        const auto type = std::to_string(positive(item.at("itemId")));
        const auto slot = positive(item.at("slot"));
        if (!definitions.contains(type) || definitions.at(type).at("slot") != slot) {
            if (!owner) continue;
            throw Error(definitions.contains(type) ? "EQUIPMENT_SLOT_CHANGED" : "UNKNOWN_EQUIPMENT_TYPE");
        }
        const auto id = identifier(key);
        const auto& meta = section(metadata, key);
        const auto ranks = gear::ranks(meta);
        const bool keep = item.at("locked").get<bool>() || meta.value("favorite", false) ||
                          pending.value("id", Json(0)) == id;
        if (keep && !owner) continue;
        auto& group = groups[slot];
        if (group.fixed) continue;
        if (owner) group.current = id;
        if (keep) {
            group.choices.clear();
            group.fixed = true;
        }
        group.choices.push_back({id, positive(item.at("level")), static_cast<int>(ranks.promotion),
                                 static_cast<int>(ranks.refinement)});
    }
    if (groups.size() > max_slots) throw Error("ADVISOR_LIMIT");
    return groups;
}

struct Plan {
    int levels = -1;
    int changes = 0;
    std::array<int, max_slots> ids{};

    bool preferred(const Plan& other) const {
        return changes != other.changes ? changes < other.changes : ids < other.ids;
    }
};

// A greedy choice per slot can waste a promotion or refinement at the
// participant cap. For equal capped totals a higher combined item level
// dominates all lower levels. Keep one plan for each of the 17 x 17 pairs.
using Frontier = std::array<std::array<Plan, cap + 1>, cap + 1>;
Frontier combinations(const Slots& groups) {
    Frontier current{};
    current[0][0].levels = 0;
    std::size_t index = 0;
    for (const auto& [slot, group] : groups) {
        Frontier next{};
        for (int p = 0; p <= cap; ++p) {
            for (int r = 0; r <= cap; ++r) {
                const auto& base = current[p][r];
                if (base.levels < 0) continue;
                for (const auto& item : group.choices) {
                    auto& best = next[std::min(cap, p + item.promotion)][std::min(cap, r + item.refinement)];
                    if (base.levels + item.level < best.levels) continue;
                    auto proposal = base;
                    proposal.levels += item.level;
                    proposal.changes += item.id != group.current;
                    proposal.ids[index] = item.id;
                    if (proposal.levels > best.levels || proposal.preferred(best)) best = proposal;
                }
            }
        }
        ++index;
        current = next;
    }
    return current;
}

Json sample(const Json& state, int avatar, const Plan& plan) {
    const auto key = std::to_string(avatar);
    const auto& member = state.at("world").at("avatars").at(key);
    // Limit each combat projection to this character's owned items.
    Json probe{{"world", {{"avatars", {{key, member}}}}}};
    const auto& ranks = section(section(state, "gear"), "items");
    for (const int id : plan.ids) {
        if (!id) break;
        const auto instance = std::to_string(id);
        auto& item = probe["equipment"]["items"][instance];
        item = state.at("equipment").at("items").at(instance);
        item["avatarId"] = avatar;
        if (ranks.contains(instance)) probe["gear"]["items"][instance] = ranks.at(instance);
    }
    return probe;
}

auto priority(const Json& values) {
    return std::tuple{number(values.at("attack")), number(values.at("defense")), number(values.at("maxHp"))};
}

Json loadout(const Json& state, const Json& source, int avatar) {
    const auto current = stats(state, avatar);
    const auto groups = candidates(state, source, avatar);
    const auto frontier = combinations(groups);
    Plan best;
    auto projected = current;
    for (const auto& row : frontier) {
        for (const auto& plan : row) {
            if (plan.levels < 0) continue;
            const auto next = stats(sample(state, avatar, plan), avatar);
            if (best.levels < 0 || priority(next) > priority(projected) ||
                (priority(next) == priority(projected) && plan.preferred(best))) {
                projected = next;
                best = plan;
            }
        }
    }
    auto changes = Json::array(), ids = Json::array(), weapons = Json::array();
    const auto& ranks = section(section(state, "gear"), "items");
    std::size_t index = 0;
    for (const auto& [slot, group] : groups) {
        const auto id = best.ids[index++];
        const auto key = std::to_string(id);
        const auto& item = state.at("equipment").at("items").at(key);
        const auto& metadata = section(ranks, key);
        const auto rank = gear::ranks(metadata);
        ids.push_back(id);
        const auto& kind = section(types(source, "gear"), std::to_string(positive(item.at("itemId"))));
        if (kind.value("kind", "") == "weapon") weapons.push_back(item.at("itemId"));
        changes.push_back({{"slot", slot}, {"before", group.current}, {"id", id}, {"itemId", item.at("itemId")},
                           {"level", item.at("level")}, {"promotion", rank.promotion}, {"refinement", rank.refinement},
                           {"locked", item.at("locked")}, {"favorite", metadata.value("favorite", false)},
                           {"changed", group.current != id}});
    }
    const auto reason = activity::battle_active(state) ? "BATTLE_IN_PROGRESS" :
                        section(state, "hazards").contains("active") ? "WATER_ACTIVE" :
                        ids.empty() ? "NO_RECOMMENDATION" : !best.changes ? "ADVISOR_UNCHANGED" : "";
    return {{"avatarId", avatar}, {"level", state.at("world").at("avatars").at(std::to_string(avatar)).value("level", 1)},
            {"current", current}, {"projected", projected}, {"delta", difference(current, projected)},
            {"ids", ids}, {"changes", changes}, {"weapons", weapons}, {"canWear", !*reason}, {"reason", reason}};
}

// Every row represents a single next action against the same real inventory.
// Do not pool materials across upgrades or create temporary paid levels.
Json training_step(const Json& base, const Json& stored, const Json& source, const Json& current,
                   std::string_view action, const Json& args, const Json& step) {
    const auto& cost = step.at("cost");
    auto candidate = base;
    auto& bag = candidate["inventory"] = Json::object();
    for (const auto& [id, count] : cost.items())
        if (stored.contains(id)) bag[id] = stored.at(id);
    Json row{{"cost", cost}, {"minLevel", step.value("minLevel", 1)},
             {"minPromoteLevel", step.value("minPromoteLevel", 0)}, {"reason", ""}, {"ready", false},
             {"hpGain", 0}, {"defenseGain", 0}, {"attackGain", 0}};
    try {
        training::apply(candidate, action, args, source, false);
    } catch (const Error& error) {
        const std::string_view reason = error.what();
        if (reason != "TRAINING_REQUIREMENTS" && reason != "INSUFFICIENT_ITEMS" &&
            reason != "SKILL_LIMIT" && reason != "INCOMPATIBLE_TALENTS" && reason != "TALENT_ALREADY_UNLOCKED") throw;
        row["reason"] = error.what();
        return row;
    }
    const auto gain = difference(current, stats(candidate, positive(args.at("avatarId"))));
    row["hpGain"] = gain.at("maxHp");
    row["defenseGain"] = gain.at("defense");
    row["attackGain"] = gain.at("attack");
    if (gain.at("maxHp") == 0 && gain.at("attack") == 0 && gain.at("defense") == 0)
        row["reason"] = "ADVISOR_CAP";
    else row["ready"] = true;
    return row;
}

void training_options(Json& suggestion, const Json& state, const Json& source, int avatar) {
    const auto key = std::to_string(avatar);
    const auto& config = section(section(source, "training"), key);
    const auto& member = state.at("world").at("avatars").at(key);
    suggestion["promoteLevel"] = number(member.value("promoteLevel", Json(0)), 0, 255);
    auto& options = suggestion["skills"] = Json::array();
    if (config.empty()) return;
    Plan worn;
    std::size_t index = 0;
    for (const auto& item : suggestion.at("changes")) {
        const auto before = number(item.at("before"));
        if (before) worn.ids[index++] = static_cast<int>(before);
    }
    const auto base = sample(state, avatar, worn);
    const auto& current = suggestion.at("current");
    const auto& stored = section(state, "inventory");
    const auto& skills = section(member, "skillLevelMap");
    for (const auto& [id, steps] : section(config, "skills").items()) {
        const auto level = number(skills.value(id, Json(1)), 1, 255);
        if (level > static_cast<std::int64_t>(steps.size())) continue;
        const auto& step = steps.at(static_cast<std::size_t>(level - 1));
        const Json args{{"avatarId", avatar}, {"skillId", identifier(id)}, {"oldLevel", level}};
        auto row = training_step(base, stored, source, current, "avatar.skill", args, step);
        row["skillId"] = args.at("skillId");
        row["oldLevel"] = level;
        row["nextLevel"] = level + 1;
        options.push_back(std::move(row));
    }
    std::sort(options.begin(), options.end(), [](const Json& left, const Json& right) {
        if (left.at("ready") != right.at("ready")) return left.at("ready").get<bool>();
        return positive(left.at("skillId")) < positive(right.at("skillId"));
    });
    const auto learned = member.contains("talentIdList") ? member.at("talentIdList").size() : 0;
    if (config.contains("talents") && learned < config.at("talents").size()) {
        const auto& step = config.at("talents").at(learned);
        const Json args{{"avatarId", avatar}, {"talentId", step.at("id")}};
        auto row = training_step(base, stored, source, current, "avatar.talent", args, step);
        row["talentId"] = args.at("talentId");
        suggestion["talent"] = std::move(row);
    }
}

std::set<int> unique_ids(const Json& values) {
    if (!values.is_array() || values.empty() || values.size() > max_slots) throw Error("INVALID_BATCH");
    std::set<int> ids;
    for (const auto& value : values)
        if (!ids.insert(positive(value)).second) throw Error("DUPLICATE_ID");
    return ids;
}
} // namespace

Json recommend(const Json& state, const Json& source, std::int32_t avatar_id) {
    auto advice = loadout(state, source, avatar_id);
    training_options(advice, state, source, avatar_id);
    return advice;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t, bool) {
    if (action != "advisor.wear") return false;
    fields(args, {"avatarId", "ids"});
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    const auto avatar = positive(args.at("avatarId"));
    const auto supplied = unique_ids(args.at("ids"));
    const auto plan = loadout(state, rules, avatar);
    if (plan.at("ids").empty()) throw Error("NO_RECOMMENDATION");
    if (supplied != unique_ids(plan.at("ids"))) throw Error("ADVISOR_STALE");
    if (!plan.at("canWear").get<bool>()) throw Error("ADVISOR_UNCHANGED");
    // The generic loadout operation can swap with a different owner. Only
    // submit the independently computed set confirmed by this player.
    auto proposed = equipment::loadout(state, {{"avatarId", avatar}, {"ids", plan.at("ids")}}, rules);
    state.at("equipment").swap(proposed);
    return true;
}
} // namespace io::xiaohua::domain::advisor
