#include "levels.hpp"
#include <io/xiaohua/domain/progression.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::progression {
namespace {
using levels::advance;
using levels::check_curve;
using levels::max_level;
using levels::owned;
constexpr std::int64_t max_time = 253402300799;
constexpr std::size_t max_entries = 4096;
using rule_data::fields;
using rule_data::section;

void check_items(const Json& items, const Json& rules) {
    economy::validate_bundle(items, rules);
}

void check_player(const Json& player, const Json& rules) {
    fields(player, {"exp", "sources"}, {"rewards", "experienceEvents"});
    const auto cap = check_curve(player.at("exp"));
    const auto& sources = section(player, "sources");
    if (sources.empty() || sources.size() > max_entries) throw Error("INVALID_EXP_SOURCES");
    for (const auto& [id, amount] : sources.items()) {
        identifier(id);
        positive(amount);
    }
    const auto& events = section(player, "experienceEvents");
    if (!events.empty()) {
        if (events.size() > 128) throw Error("TOO_MANY_EXP_EVENTS");
        const SignalSources catalogue(rules);
        std::set<std::pair<std::string, std::int32_t>> bound;
        for (const auto& [key, event] : events.items()) {
            fields(event, {"signal", "id", "dailyLimit"});
            if (!sources.contains(key)) throw Error("UNKNOWN_EXP_SOURCE");
            const auto name = text(event.at("signal"), 32);
            const auto id = positive(event.at("id"));
            number(event.at("dailyLimit"), 1, 1000);
            if (!catalogue.contains(name, id)) throw Error("UNKNOWN_EXP_EVENT");
            if (!bound.emplace(name, id).second) throw Error("DUPLICATE_EXP_EVENT");
        }
    }
    for (const auto& [key, reward] : section(player, "rewards").items()) {
        const auto level = identifier(key);
        if (level < 2 || level > cap) throw Error("INVALID_REWARD_LEVEL");
        fields(reward, {"rewardId", "items"});
        positive(reward.at("rewardId"));
        check_items(reward.at("items"), rules);
    }
}

// Both factors of any one debit fit in signed 32 bits. Check the sum before
// adding another material, since several materials may share one fee.
void debit(Json& cost, const std::string& id, std::int64_t units) {
    const auto total = units + (cost.contains(id) ? positive(cost.at(id)) : 0);
    if (total > INT32_MAX) throw Error("STACK_LIMIT");
    cost[id] = total;
    if (cost.size() > 128) throw Error("INVALID_ITEMS");
}

void charge(Json& cost, const std::string& id, const Json& material, std::int64_t count) {
    debit(cost, id, count);
    for (const auto& [item, amount] : section(material, "cost").items()) {
        identifier(item);
        debit(cost, item, count * positive(amount));
    }
}

const Json& promotions(const Json& avatar) {
    static const Json none = Json::array();
    return avatar.contains("promotions") ? avatar.at("promotions") : none;
}

void check_avatar(const Json& avatar, const Json& rules) {
    fields(avatar, {"exp", "materials"}, {"promotions", "targetMaterial"});
    const auto cap = check_curve(avatar.at("exp"));
    const auto& materials = section(avatar, "materials");
    if (materials.empty() || materials.size() > max_entries) throw Error("INVALID_EXP_MATERIALS");
    for (const auto& [id, material] : materials.items()) {
        identifier(id);
        fields(material, {"exp"}, {"cost"});
        positive(material.at("exp"));
        Json total = Json::object();
        charge(total, id, material, 1);
        check_items(total, rules);
    }
    if (avatar.contains("targetMaterial") &&
        !materials.contains(std::to_string(positive(avatar.at("targetMaterial"))))) throw Error("UNKNOWN_EXP_MATERIAL");
    const auto& steps = promotions(avatar);
    if (!steps.is_array() || steps.size() >= avatar.at("exp").size()) throw Error("INVALID_PROMOTIONS");
    std::int64_t last = 1;
    for (const auto& step : steps) {
        fields(step, {"level", "cost"}, {"minPlayerLevel"});
        last = number(step.at("level"), last + 1, cap - 1);
        if (step.contains("minPlayerLevel")) number(step.at("minPlayerLevel"), 1, max_level);
        check_items(step.at("cost"), rules);
    }
}

std::int64_t player_level(const Json& profile) {
    if (!profile.contains("level")) throw Error("INCOMPATIBLE_PROGRESSION");
    return number(profile.at("level"), 1, max_level);
}

void award(Json& profile, const Json& args, const Json& config) {
    fields(args, {"id"});
    const auto key = std::to_string(positive(args.at("id")));
    const auto& sources = config.at("sources");
    if (!sources.contains(key)) throw Error("UNKNOWN_EXP_SOURCE");
    const auto& curve = config.at("exp");
    const auto cap = static_cast<std::int64_t>(curve.size()) + 1;
    const auto level = player_level(profile);
    if (level >= cap) throw Error("LEVEL_LIMIT");

    auto next = profile;
    advance(next, curve, level, cap, positive(sources.at(key)));
    const auto& rewards = section(config, "rewards");
    const auto& existing = section(profile, "levelRewards");
    // Never recreate rewards for imported levels or for levels reached again
    // after a manual profile edit. An earned reward survives rule changes.
    const auto reached = positive(next.at("level"));
    for (auto i = level + 1; i <= reached; ++i) {
        const auto id = std::to_string(i);
        if (rewards.contains(id) && !existing.contains(id)) {
            const auto& reward = rewards.at(id);
            next["levelRewards"][id] = {{"rewardId", reward.at("rewardId")}, {"pendingRewards", reward.at("items")}};
        }
    }
    profile.swap(next);
}

void claim(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"level"});
    const auto key = std::to_string(number(args.at("level"), 2, max_level));
    auto& profile = state.at("profile");
    if (!section(profile, "levelRewards").contains(key)) throw Error("REWARD_NOT_READY");
    auto& entry = profile.at("levelRewards").at(key);
    if (entry.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    fields(entry, {"rewardId", "pendingRewards"});
    const auto id = positive(entry.at("rewardId"));
    if (entry.at("pendingRewards").empty()) throw Error("INVALID_ITEMS");
    Json claimed = {{"rewardId", id}, {"claimedAt", now}};
    economy::grant(state, entry.at("pendingRewards"), rules);
    entry.swap(claimed);
}

std::int64_t experience(const Json& items, const Json& materials, Json& cost) {
    if (!items.is_object() || items.empty() || items.size() > 32) throw Error("INVALID_ITEMS");
    std::int64_t earned = 0;
    for (const auto& [id, amount] : items.items()) {
        identifier(id);
        if (!materials.contains(id)) throw Error("UNKNOWN_EXP_MATERIAL");
        const auto& material = materials.at(id);
        const auto count = number(amount, 1);
        earned += count * positive(material.at("exp"));
        // At most 254 steps plus one saved balance, each bounded by INT32_MAX.
        // Check after every product, before another large product can be added.
        if (earned > max_level * INT32_MAX) throw Error("EXP_OVERFLOW");
        charge(cost, id, material, count);
    }
    return earned;
}

void train(Json& state, std::string_view action, const Json& args, const Json& config) {
    const bool promote = action == "avatar.promote";
    const bool target = action == "avatar.advance";
    if (promote) fields(args, {"avatarId"});
    else if (target) fields(args, {"avatarId", "targetLevel"});
    else fields(args, {"avatarId", "items"});
    auto& saved = owned(state, args);
    const auto& steps = promotions(config);
    const auto& curve = config.at("exp");
    const auto level = saved.contains("level") ? positive(saved.at("level")) : 1;
    auto stage = saved.contains("promoteLevel") ? number(saved.at("promoteLevel")) : 0;
    const auto stages = static_cast<std::int64_t>(steps.size());
    const auto ceiling = [&](std::int64_t index) -> std::int64_t {
        return index < stages ? positive(steps.at(index).at("level")) : static_cast<std::int64_t>(curve.size()) + 1;
    };
    // A new curve may be shorter or have different gates than a legacy save.
    // Refuse to rewrite the avatar until the operator restores compatible rules.
    if (stage > stages || level > ceiling(stage) || (stage && level < ceiling(stage - 1)))
        throw Error("INCOMPATIBLE_PROGRESSION");

    Json cost = Json::object();
    std::int64_t earned = 0;
    std::int64_t requested = 0;
    if (promote) {
        if (stage == stages) throw Error("PROMOTION_LIMIT");
        if (level < ceiling(stage)) throw Error("PROMOTION_LOCKED");
        const auto& step = steps.at(stage);
        if (step.contains("minPlayerLevel") && player_level(state.at("profile")) < positive(step.at("minPlayerLevel")))
            throw Error("PROMOTION_LOCKED");
        cost = step.at("cost");
        ++stage;
    } else if (target) {
        if (!config.contains("targetMaterial")) throw Error("TARGET_LEVEL_DISABLED");
        requested = number(args.at("targetLevel"), 2, max_level);
        if (requested <= level || requested > ceiling(stage)) throw Error("INVALID_TARGET_LEVEL");
        const auto key = std::to_string(positive(config.at("targetMaterial")));
        const auto& material = config.at("materials").at(key);
        const auto unit = positive(material.at("exp"));
        std::int64_t needed = -number(saved.value("exp", Json(0)));
        for (auto i = level; i < requested; ++i) needed += positive(curve.at(i - 1));
        if (needed > 0) {
            const auto count = (needed + unit - 1) / unit;
            if (count > INT32_MAX) throw Error("STACK_LIMIT");
            charge(cost, key, material, count);
            earned = count * unit;
        }
    } else {
        if (level == ceiling(stage)) throw Error("LEVEL_LIMIT");
        earned = experience(args.at("items"), config.at("materials"), cost);
    }

    auto next = saved;
    // Keep surplus as credit. Never cross the requested level or promotion
    // ceiling, and only debit the materials needed after existing credit.
    advance(next, curve, level, target ? requested : ceiling(stage), earned);
    next["promoteLevel"] = stage;
    if (!cost.empty()) economy::consume(state, cost);
    saved.swap(next);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& config = section(rules, "progression");
    fields(config, {}, {"player", "avatar"});
    if (config.contains("player")) check_player(config.at("player"), rules);
    if (config.contains("avatar")) check_avatar(config.at("avatar"), rules);
}

Json catalog(const Json& rules) {
    return section(rules, "progression");
}

// Only trusted signals emitted by a successful server action reach this
// method. A stack purchase generates one event, regardless of stack size.
void after(Json& state, const Signals& signals, const Json& rules, std::int64_t now) {
    const auto& config = section(section(rules, "progression"), "player");
    const auto& events = section(config, "experienceEvents");
    if (events.empty() || signals.empty()) return;
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    auto& profile = state.at("profile");
    const auto cap = static_cast<std::int64_t>(config.at("exp").size()) + 1;
    const auto day = economy::period(now, "daily");
    for (const auto& [key, def] : events.items()) {
        if (player_level(profile) >= cap) return;
        const auto& name = def.at("signal").get_ref<const std::string&>();
        if (std::ranges::none_of(signals, [&](const auto& event) {
                return event.type == name && def.at("id") == event.id;
            })) continue;
        const auto& log = section(profile, "experienceEvents");
        if (log.contains("day") && number(log.at("day")) > day) throw Error("CLOCK_ROLLBACK");
        const auto count = log.value("day", Json(-1)) == day
            ? number(section(log, "counts").value(key, Json(0)), 0, 1000) : 0;
        if (count >= positive(def.at("dailyLimit"))) continue;
        // award swaps the profile, so look up its daily log again afterwards.
        award(profile, {{"id", identifier(key)}}, config);
        auto& current = profile["experienceEvents"];
        if (current.is_null() || current.at("day") != day)
            current = {{"day", day}, {"counts", Json::object()}};
        current.at("counts")[key] = count + 1;
    }
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin) {
    if (action != "player.exp" && action != "player.level.claim" &&
        action != "avatar.upgrade" && action != "avatar.advance" && action != "avatar.promote") return false;
    if (action == "player.exp" && !admin) throw Error("ADMIN_REQUIRED");
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
    const auto& config = section(rules, "progression");
    if (action == "player.level.claim") {
        claim(state, args, rules, now);
    } else if (action == "player.exp") {
        if (!config.contains("player")) throw Error("PROGRESSION_DISABLED");
        award(state.at("profile"), args, config.at("player"));
    } else {
        if (!config.contains("avatar")) throw Error("PROGRESSION_DISABLED");
        train(state, action, args, config.at("avatar"));
    }
    return true;
}
} // namespace io::xiaohua::domain::progression
