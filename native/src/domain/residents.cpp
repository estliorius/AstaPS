#include <io/xiaohua/domain/residents.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/training.hpp>
#include "levels.hpp"

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::residents {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_events = 256;
constexpr std::size_t max_history = 1024;

std::string key(const Json& id) {
    return std::to_string(positive(id));
}

const Json& curve(const Json& rules, const Json& avatar) {
    const auto& config = section(section(rules, "training"), key(avatar));
    const auto& friendship = section(config, "friendship");
    if (!friendship.contains("exp")) throw Error("FRIENDSHIP_DISABLED");
    return friendship.at("exp");
}

void verify_avatar(const Json& record, const Json& args) {
    if (positive(args.at("avatarId")) != positive(record.at("avatarId")))
        throw Error("RESIDENT_AVATAR_MISMATCH");
}

void verify_home(const Json& state, std::int64_t now) {
    const auto& home = section(state, "housing");
    if (home.empty()) throw Error("HOME_REQUIRED");
    if (home.at("mode") != "view") throw Error("HOME_EDIT_ACTIVE");
    if (number(home.at("lastAt"), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
}

// Home layout GUIDs are one-based list positions, scoped to this account.
// The exact placement is pinned at summon and checked again at each step.
const Json& placement(const Json& state, const Json& definition, const Json& guid) {
    const auto& home = state.at("housing");
    const auto& list = home.at("placements");
    const auto index = static_cast<std::size_t>(number(guid, 1, 128) - 1);
    const auto& furniture = section(home, "furniture");
    const auto& type = definition.at("furnitureId");
    if (!list.is_array() || index >= list.size() || list.at(index).at("furnitureId") != type ||
        !furniture.contains(key(type)) || number(furniture.at(key(type))) < 1)
        throw Error("RESIDENT_FURNITURE_REQUIRED");
    return list.at(index);
}

void verify_active(Json& state, const Json& active, std::int64_t now) {
    if (active.empty()) throw Error("RESIDENT_EVENT_REQUIRED");
    if (now >= number(active.at("expiresAt"), 1, last_second)) throw Error("RESIDENT_EVENT_EXPIRED");
    levels::owned(state, active);
    if (placement(state, active.at("definition"), active.at("guid")) != active.at("placement"))
        throw Error("RESIDENT_FURNITURE_REQUIRED");
}

// A claim can always grant its items at the friendship cap. Only the amount
// still useful on the configured training curve occupies home storage.
std::int64_t room(Json& state, const Json& rules, const Json& id) {
    const auto& steps = curve(rules, id);
    const Json actor{{"avatarId", id}};
    const auto& avatar = levels::owned(state, actor);
    const auto level = number(avatar.value("fetterLevel", Json(1)), 1, levels::max_level);
    auto remaining = -number(avatar.value("fetterExp", Json(0)));
    for (std::size_t i = static_cast<std::size_t>(level - 1); i < steps.size(); ++i)
        remaining += positive(steps.at(i));
    return std::max<std::int64_t>(remaining, 0);
}

void credit(Json& state, const Json& rules, const Json& id, const Json& exp) {
    auto& data = state.at("residents");
    const auto& balances = section(data, "balances");
    const auto owner = key(id);
    const auto saved = number(balances.value(owner, Json(0)));
    const auto amount = std::min<std::int64_t>(positive(exp), room(state, rules, id) - saved);
    if (amount <= 0) return;
    auto total = amount;
    for (const auto& value : balances) total += positive(value);
    if (total > positive(rules.at("residents").at("storeLimit"))) throw Error("RESIDENT_STORE_FULL");
    data["balances"][owner] = saved + amount;
}

void collect(Json& state, const Json& args, const Json& rules) {
    fields(args, {});
    auto& data = state.at("residents");
    const auto& balances = section(data, "balances");
    if (balances.empty()) throw Error("NO_RESIDENT_EXP");
    for (const auto& [owner, saved] : balances.items()) {
        const int avatar = identifier(owner);
        const auto amount = std::min<std::int64_t>(positive(saved), room(state, rules, avatar));
        // This trusted grant takes both the beneficiary and the amount from
        // the staged ledger. The public collect command accepts no fields.
        if (amount) training::apply(state, "avatar.friendship", {{"avatarId", avatar}, {"exp", amount}}, rules, true);
    }
    data.erase("balances");
}

void summon(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"eventId", "avatarId", "guid"});
    const auto id = key(args.at("eventId"));
    const auto& events = section(config, "events");
    if (!events.contains(id)) throw Error("UNKNOWN_RESIDENT_EVENT");
    const auto& spec = events.at(id);
    verify_avatar(spec, args);
    const auto& owner = levels::owned(state, spec);
    auto& data = state.at("residents");
    const auto& history = section(data, "claimed");
    const auto& pending = section(data, "pending");
    if (history.contains(id)) throw Error("REWARD_ALREADY_CLAIMED");
    if (pending.contains(id)) throw Error("RESIDENT_REWARD_PENDING");
    if (history.size() + pending.size() >= max_history) throw Error("HISTORY_FULL");
    if (spec.contains("requiresEvent") && !history.contains(key(spec.at("requiresEvent"))))
        throw Error("RESIDENT_EVENT_LOCKED");
    if (number(owner.value("fetterLevel", Json(1)), 1, levels::max_level) < spec.value("minFriendship", 1))
        throw Error("FRIENDSHIP_LEVEL_REQUIRED");
    const auto& active = section(data, "active");
    if (!active.empty() && number(active.at("expiresAt"), 1, last_second) > now)
        throw Error("RESIDENT_EVENT_ACTIVE");
    const auto& furniture = placement(state, spec, args.at("guid"));
    const auto duration = positive(spec.at("seconds"));
    if (now > last_second - duration) throw Error("INVALID_TIME");
    auto record = args;
    record["definition"] = spec;
    record["placement"] = furniture;
    record["expiresAt"] = now + duration;
    data["active"] = std::move(record);
}

void talk(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"talkId", "avatarId"});
    const auto id = key(args.at("talkId"));
    const auto& daily = section(section(rules, "residents"), "daily");
    auto& data = state.at("residents");
    const auto& active = section(data, "active");
    if (!active.empty() && active.at("definition").at("choices").contains(id)) {
        verify_avatar(active, args);
        verify_active(state, active, now);
        if (active.contains("talkId")) throw Error("RESIDENT_TALK_SELECTED");
        data.at("active")["talkId"] = args.at("talkId");
        return;
    }
    if (!daily.contains(id)) throw Error("UNKNOWN_RESIDENT_TALK");
    const auto& spec = daily.at(id);
    verify_avatar(spec, args);
    levels::owned(state, spec);
    const auto today = economy::period(now, "daily");
    const auto& history = section(data, "daily");
    if (history.contains(id)) {
        const auto last = number(history.at(id).at("period"));
        if (last > today) throw Error("CLOCK_ROLLBACK");
        if (last == today) throw Error("RESIDENT_ALREADY_TALKED");
    } else if (history.size() >= max_history) throw Error("HISTORY_FULL");
    credit(state, rules, spec.at("avatarId"), spec.at("exp"));
    data["daily"][id] = {{"period", today}, {"avatarId", spec.at("avatarId")}, {"talkedAt", now}};
}

void finish(Json& state, const Json& args, std::int64_t now, bool cancel) {
    fields(args, {"eventId"});
    const auto id = key(args.at("eventId"));
    auto& data = state.at("residents");
    const auto& active = section(data, "active");
    if (active.empty() || active.at("eventId") != args.at("eventId")) throw Error("RESIDENT_EVENT_REQUIRED");
    if (!cancel) {
        verify_active(state, active, now);
        if (!active.contains("talkId")) throw Error("RESIDENT_TALK_REQUIRED");
        if (section(data, "claimed").contains(id)) throw Error("REWARD_ALREADY_CLAIMED");
        if (section(data, "pending").contains(id)) throw Error("RESIDENT_REWARD_PENDING");
        const auto& choice = active.at("definition").at("choices").at(key(active.at("talkId")));
        economy::consume(state, choice.at("cost"));
        data["pending"][id] = {{"avatarId", active.at("avatarId")}, {"eventId", active.at("eventId")},
                               {"guid", active.at("guid")}, {"talkId", active.at("talkId")}, {"finishedAt", now},
                               {"rewards", choice.at("rewards")}, {"exp", choice.at("exp")}};
    }
    data.erase("active");
}

void claim(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"eventId", "avatarId"});
    const auto id = key(args.at("eventId"));
    auto& data = state.at("residents");
    if (section(data, "claimed").contains(id)) throw Error("REWARD_ALREADY_CLAIMED");
    const auto& record = section(section(data, "pending"), id);
    if (record.empty()) throw Error("RESIDENT_REWARD_REQUIRED");
    verify_avatar(record, args);
    credit(state, rules, record.at("avatarId"), record.at("exp"));
    economy::grant(state, record.at("rewards"), rules);
    data["claimed"][id] = {{"avatarId", record.at("avatarId")}, {"talkId", record.at("talkId")}, {"claimedAt", now}};
    data.at("pending").erase(id);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.contains("residents")) return;
    const auto& config = section(rules, "residents");
    fields(config, {"storeLimit"}, {"daily", "events"});
    if (section(rules, "housing").empty()) throw Error("HOME_REQUIRED");
    const auto limit = positive(config.at("storeLimit"));
    const auto& events = section(config, "events");
    const auto& daily = section(config, "daily");
    if (events.size() > max_events || daily.size() > max_events || (events.empty() && daily.empty()))
        throw Error("INVALID_RESIDENT_RULES");
    std::set<int> talks;
    auto check_talk = [&](const std::string& id, const Json& talk) {
        if (!talks.insert(identifier(id)).second) throw Error("DUPLICATE_RESIDENT_TALK");
        text(talk.at("name"), 64);
        text(talk.at("reply"), 256);
        number(talk.at("exp"), 1, limit);
    };
    for (const auto& [id, talk] : daily.items()) {
        fields(talk, {"avatarId", "name", "reply", "exp"});
        curve(rules, talk.at("avatarId"));
        check_talk(id, talk);
    }
    for (const auto& [id, spec] : events.items()) {
        identifier(id);
        fields(spec, {"avatarId", "name", "furnitureId", "seconds", "choices"}, {"requiresEvent", "minFriendship"});
        text(spec.at("name"), 64);
        number(spec.at("seconds"), 1, 86400);
        const auto cap = levels::check_curve(curve(rules, spec.at("avatarId")));
        number(spec.value("minFriendship", Json(1)), 1, cap);
        const auto& furniture = section(section(rules, "housing"), "furniture");
        if (!furniture.contains(key(spec.at("furnitureId")))) throw Error("UNKNOWN_FURNITURE");
        const auto& choices = section(spec, "choices");
        if (choices.empty() || choices.size() > 8) throw Error("INVALID_RESIDENT_RULES");
        for (const auto& [talk_id, talk] : choices.items()) {
            fields(talk, {"name", "reply", "cost", "rewards", "exp"});
            check_talk(talk_id, talk);
            economy::validate_bundle(talk.at("cost"), rules);
            economy::validate_bundle(talk.at("rewards"), rules);
        }
    }
    for (const auto& [id, spec] : events.items()) {
        auto current = id;
        std::set<std::string> path;
        while (events.at(current).contains("requiresEvent")) {
            if (!path.insert(current).second) throw Error("RESIDENT_EVENT_CYCLE");
            current = key(events.at(current).at("requiresEvent"));
            if (!events.contains(current)) throw Error("UNKNOWN_RESIDENT_EVENT");
            verify_avatar(events.at(current), spec);
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "residents");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool) {
    const bool cancel = action == "residents.cancel";
    if (!cancel && action != "residents.summon" && action != "residents.talk" && action != "residents.finish" &&
        action != "residents.claim" && action != "residents.collect") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& data = section(state, "residents");
    const auto& config = section(rules, "residents");
    if (!cancel) {
        if (config.empty()) throw Error("RESIDENTS_DISABLED");
        verify_home(state, now);
    }
    if (number(data.value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");

    // A failed bag grant or training operation rolls back the whole ledger.
    Json next = state;
    next["residents"]["lastAt"] = now;
    if (action == "residents.summon") summon(next, args, config, now);
    else if (action == "residents.talk") talk(next, args, rules, now);
    else if (action == "residents.claim") claim(next, args, rules, now);
    else if (action == "residents.collect") collect(next, args, rules);
    else finish(next, args, now, cancel);
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::residents
