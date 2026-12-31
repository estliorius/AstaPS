#include <io/xiaohua/domain/training.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include "levels.hpp"

#include <set>

namespace io::xiaohua::domain::training {
namespace {
using rule_data::fields;
using rule_data::section;
using levels::max_level;

void validate_step(const Json& step, bool talent, const Json& rules) {
    if (talent) fields(step, {"cost", "id"}, {"minLevel", "minPromoteLevel"});
    else fields(step, {"cost"}, {"minLevel", "minPromoteLevel"});
    if (step.contains("minLevel")) number(step.at("minLevel"), 1, max_level);
    if (step.contains("minPromoteLevel")) number(step.at("minPromoteLevel"), 0, max_level);
    economy::validate_bundle(step.at("cost"), rules);
}

void pay(Json& state, const Json& avatar, const Json& step) {
    if (number(avatar.value("level", Json(1)), 1, max_level) < step.value("minLevel", 1) ||
        number(avatar.value("promoteLevel", Json(0)), 0, max_level) < step.value("minPromoteLevel", 0))
        throw Error("TRAINING_REQUIREMENTS");
    economy::consume(state, step.at("cost"));
}

std::set<std::int32_t> checked_set(const Json& list, std::size_t limit, std::int32_t upper = INT32_MAX) {
    if (!list.is_array() || list.size() > limit) throw Error("INVALID_TRAINING_HISTORY");
    std::set<std::int32_t> values;
    for (const auto& id : list) {
        const auto value = positive(id);
        if (value > upper || !values.insert(value).second) throw Error("INVALID_TRAINING_HISTORY");
    }
    return values;
}

void upgrade(Json& state, Json& avatar, const Json& config, const Json& args) {
    fields(args, {"avatarId", "skillId", "oldLevel"});
    const auto key = std::to_string(positive(args.at("skillId")));
    const auto& skills = section(config, "skills");
    if (!skills.contains(key)) throw Error("UNKNOWN_SKILL");
    const auto& learned = section(avatar, "skillLevelMap");
    const auto level = number(learned.value(key, Json(1)), 1, max_level);
    if (level != positive(args.at("oldLevel"))) throw Error("SKILL_LEVEL_CHANGED");
    const auto& steps = skills.at(key);
    if (level > static_cast<std::int64_t>(steps.size())) throw Error("SKILL_MAX_LEVEL");
    if (!learned.contains(key) && learned.size() >= max_skills) throw Error("SKILL_LIMIT");
    pay(state, avatar, steps.at(static_cast<std::size_t>(level - 1)));
    avatar["skillLevelMap"][key] = level + 1;
}

void unlock(Json& state, Json& avatar, const Json& config, const Json& args) {
    fields(args, {"avatarId", "talentId"});
    const auto id = positive(args.at("talentId"));
    if (!config.contains("talents")) throw Error("TALENTS_DISABLED");
    const auto& steps = config.at("talents");
    const auto owned = checked_set(avatar.value("talentIdList", Json::array()), max_talents);
    if (owned.contains(id)) throw Error("TALENT_ALREADY_UNLOCKED");
    // Legacy saves use a set. Accept any order, but never reinterpret a hole
    // in the unlocked prefix as a paid prerequisite after a rule change.
    if (owned.size() > steps.size()) throw Error("INCOMPATIBLE_TALENTS");
    for (std::size_t i = 0; i < owned.size(); ++i) {
        if (!owned.contains(positive(steps.at(i).at("id")))) throw Error("INCOMPATIBLE_TALENTS");
    }
    if (owned.size() == steps.size()) throw Error("TALENT_LIMIT");
    const auto& next = steps.at(owned.size());
    if (next.at("id") != id) throw Error("TALENT_OUT_OF_ORDER");
    pay(state, avatar, next);
    avatar["talentIdList"].push_back(id);
}

void friendship(Json& state, Json& avatar, const Json& config, const Json& args,
                const Json& rules, bool grant, bool admin) {
    if (grant && !admin) throw Error("ADMIN_REQUIRED");
    if (!config.contains("friendship")) throw Error("FRIENDSHIP_DISABLED");
    const auto& friendship = config.at("friendship");
    const auto& curve = friendship.at("exp");
    const auto cap = static_cast<std::int64_t>(curve.size()) + 1;
    const auto level = number(avatar.value("fetterLevel", Json(1)), 1, max_level);
    if (grant) {
        fields(args, {"avatarId", "exp"});
        if (level >= cap) throw Error("FRIENDSHIP_MAX_LEVEL");
        Json record{{"exp", avatar.value("fetterExp", Json(0))}};
        levels::advance(record, curve, level, cap, positive(args.at("exp")));
        avatar["fetterLevel"] = record.at("level");
        avatar["fetterExp"] = record.at("exp");
        return;
    }
    fields(args, {"avatarId", "level"});
    const auto requested = positive(args.at("level"));
    const auto key = std::to_string(requested);
    const auto& rewards = section(friendship, "rewards");
    if (!rewards.contains(key)) throw Error("UNKNOWN_FRIENDSHIP_REWARD");
    if (level < requested) throw Error("FRIENDSHIP_LEVEL_REQUIRED");
    const auto claimed = checked_set(avatar.value("rewardedFetterLevels", Json::array()), max_level, max_level);
    if (requested <= number(avatar.value("fetterRewardFloor", Json(0))) || claimed.contains(requested))
        throw Error("REWARD_ALREADY_CLAIMED");
    economy::grant(state, rewards.at(key).at("items"), rules);
    avatar["rewardedFetterLevels"].push_back(requested);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& configs = section(rules, "training");
    if (configs.size() > 4096) throw Error("TOO_MANY_AVATARS");
    for (const auto& [key, config] : configs.items()) {
        identifier(key);
        fields(config, {}, {"skills", "talents", "friendship"});
        const auto& skills = section(config, "skills");
        if (skills.size() > max_skills) throw Error("SKILL_LIMIT");
        for (const auto& [id, steps] : skills.items()) {
            identifier(id);
            if (!steps.is_array() || steps.empty() || steps.size() >= max_level) throw Error("INVALID_SKILL_LEVELS");
            for (const auto& step : steps) validate_step(step, false, rules);
        }
        if (config.contains("talents")) {
            const auto& steps = config.at("talents");
            if (!steps.is_array() || steps.empty() || steps.size() > max_talents) throw Error("INVALID_TALENTS");
            std::set<std::int32_t> ids;
            for (const auto& step : steps) {
                validate_step(step, true, rules);
                if (!ids.insert(positive(step.at("id"))).second) throw Error("DUPLICATE_TALENT");
            }
        }
        if (!config.contains("friendship")) continue;
        const auto& friendship = config.at("friendship");
        fields(friendship, {"exp"}, {"rewards"});
        const auto cap = levels::check_curve(friendship.at("exp"));
        for (const auto& [id, reward] : section(friendship, "rewards").items()) {
            const auto level = identifier(id);
            if (level < 2 || level > cap) throw Error("INVALID_REWARD_LEVEL");
            fields(reward, {"rewardId", "items"});
            positive(reward.at("rewardId"));
            economy::validate_bundle(reward.at("items"), rules);
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "training");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, bool admin) {
    if (action != "avatar.skill" && action != "avatar.talent" && action != "avatar.friendship" &&
        action != "avatar.friendship.claim") return false;
    if (!args.is_object() || !args.contains("avatarId")) throw Error("MISSING_FIELD");
    auto& avatar = levels::owned(state, args);
    const auto& configs = section(rules, "training");
    const auto key = std::to_string(positive(args.at("avatarId")));
    if (!configs.contains(key)) throw Error("TRAINING_DISABLED");
    const auto& config = configs.at(key);
    if (action == "avatar.skill") upgrade(state, avatar, config, args);
    else if (action == "avatar.talent") unlock(state, avatar, config, args);
    else friendship(state, avatar, config, args, rules, action == "avatar.friendship", admin);
    return true;
}
} // namespace io::xiaohua::domain::training
