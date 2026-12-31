#include <io/xiaohua/domain/journal.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/signals.hpp>

#include <set>

namespace io::xiaohua::domain::journal {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_entries = 128, max_history = 1024;

std::string key(const Json& id) { return std::to_string(positive(id)); }

const Json& settings(const Json& state, const Json& source, std::int64_t now) {
    const auto& config = section(source, "journal");
    if (config.empty()) throw Error("JOURNAL_DISABLED");
    if (section(section(state, "world"), "avatars").empty()) throw Error("EMPTY_ROSTER");
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    if (number(section(state, "journal").value("lastAt", Json(0)), 0, last_second) > now)
        throw Error("CLOCK_ROLLBACK");
    return config;
}

bool timestamp(const Json& data, const std::string& name, std::int64_t now) {
    return data.contains(name) && number(data.at(name), 0, last_second) <= now;
}

bool tutorial_read(const Json& state, const Json& entry, std::int64_t now) {
    return timestamp(section(section(state, "onboarding"), "tutorials"), key(entry.at("tutorialId")), now);
}

bool won(const Json& state, const char* kind, const Json& id) {
    const auto& record = section(section(section(state, kind), "records"), key(id));
    return number(record.value("wins", Json(0))) > 0;
}

bool earned(const Json& state, const Json& entry, std::int64_t now, bool hint) {
    const auto& scene = section(state, "scene");
    const auto& world = section(state, "world");
    if (!tutorial_read(state, entry, now)) return false;
    if (entry.contains("avatarId") && !section(world, "avatars").contains(key(entry.at("avatarId")))) return false;
    if (entry.contains("sceneId") && scene.value("sceneId", Json(0)) != entry.at("sceneId") &&
        section(scene, "visited").value(key(entry.at("sceneId")), Json(false)) != true) return false;
    if (entry.contains("entityId") &&
        !timestamp(section(section(scene, "entities"), key(entry.at("entityId"))), "usedAt", now)) return false;
    if (entry.contains("flagId") && section(scene, "flags").value(key(entry.at("flagId")), Json(false)) != true)
        return false;
    if (entry.contains("questId") &&
        !timestamp(section(section(world, "quests"), key(entry.at("questId"))), "completedAt", now)) return false;
    if (entry.contains("storyId") &&
        !timestamp(section(section(state, "stories"), key(entry.at("storyId"))), "completedAt", now)) return false;
    if (entry.contains("encounterId") && !won(state, "combat", entry.at("encounterId"))) return false;
    return hint || !entry.contains("trialId") || won(state, "trials", entry.at("trialId"));
}

// A clue may point at its own unfinished trial. Every predecessor still
// requires both the read receipt and its actual gameplay achievements.
bool unlocked(const Json& state, const Json& config, const Json& entry, std::int64_t now, bool hint = false) {
    if (!earned(state, entry, now, hint)) return false;
    const auto& read = section(section(state, "journal"), "read");
    const auto* current = &entry;
    while (current->contains("requiresEntry")) {
        const auto id = key(current->at("requiresEntry"));
        if (!timestamp(read, id, now)) return false;
        current = &config.at("entries").at(id);
        if (!earned(state, *current, now, false)) return false;
    }
    return true;
}

bool trial_available(const Json& state, const Json& source, const Json& trial, const Json& id, std::int64_t now) {
    if (won(state, "trials", id)) return false;
    if (now < number(trial.value("startAt", Json(0)), 0, last_second) ||
        now >= number(trial.value("endAt", Json(last_second)), 1, last_second)) return false;
    if (trial.contains("requiresTrial") && !won(state, "trials", trial.at("requiresTrial"))) return false;
    const auto& encounter = source.at("combat").at("encounters").at(key(trial.at("encounterId")));
    if (number(section(state, "profile").value("level", Json(1)), 1, 255) < encounter.value("minLevel", 1)) return false;
    const auto& record = section(section(section(state, "trials"), "records"), key(id));
    const auto today = economy::period(now, "daily");
    const auto day = number(record.value("period", Json(0)));
    return !record.contains("pending") && day <= today &&
           (day < today || number(record.value("attempts", Json(0))) < positive(trial.at("dailyLimit")));
}

void read_entry(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"typeId", "codexId"});
    const auto id = key(args.at("codexId"));
    const auto& entry = section(section(config, "entries"), id);
    if (entry.empty()) throw Error("UNKNOWN_CODEX");
    if (positive(args.at("typeId")) != entry.at("typeId")) throw Error("CODEX_TYPE_MISMATCH");
    if (!tutorial_read(state, entry, now)) throw Error("TUTORIAL_UNREAD");
    if (!unlocked(state, config, entry, now)) throw Error("CODEX_LOCKED");
    const auto& read = section(section(state, "journal"), "read");
    if (read.contains(id)) return;
    if (read.size() >= max_history) throw Error("JOURNAL_LIMIT");
    state["journal"]["read"][id] = now;
    state["journal"]["lastAt"] = now;
}

void claim(Json& state, const Json& args, const Json& config, const Json& rules, std::int64_t now) {
    fields(args, {"tutorialIds"});
    const auto& ids = args.at("tutorialIds");
    if (!ids.is_array() || ids.empty() || ids.size() > 32) throw Error("INVALID_BATCH");
    std::set<std::string> unique;
    for (const auto& id : ids)
        if (!unique.insert(key(id)).second) throw Error("DUPLICATE_ID");
    const auto& data = section(state, "journal");
    const auto& receipts = section(data, "claims");
    const auto& rewards = section(config, "rewards");
    for (const auto& id : unique) {
        if (!rewards.contains(id)) throw Error("UNKNOWN_TUTORIAL_REWARD");
        if (receipts.contains(id)) throw Error("REWARD_ALREADY_CLAIMED");
        const auto entry_id = key(rewards.at(id).at("entryId"));
        const auto& entry = config.at("entries").at(entry_id);
        if (!tutorial_read(state, entry, now)) throw Error("TUTORIAL_UNREAD");
        if (!timestamp(section(data, "read"), entry_id, now)) throw Error("CODEX_READ_REQUIRED");
        if (!unlocked(state, config, entry, now)) throw Error("CODEX_LOCKED");
    }
    if (receipts.size() + unique.size() > max_history) throw Error("JOURNAL_LIMIT");
    auto next = state;
    for (const auto& id : unique) {
        economy::grant(next, rewards.at(id).at("items"), rules);
        next["journal"]["claims"][id] = now;
    }
    next["journal"]["lastAt"] = now;
    state.swap(next);
}

void set_option(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"key", "value"});
    const auto id = key(args.at("key"));
    if (!section(config, "options").contains(id)) throw Error("UNKNOWN_JOURNAL_OPTION");
    const bool enabled = number(args.at("value"), 0, 1) == 1;
    const auto& values = section(section(state, "journal"), "options");
    if (!values.contains(id) && values.size() >= max_history) throw Error("JOURNAL_LIMIT");
    state["journal"]["options"][id] = enabled;
    state["journal"]["lastAt"] = now;
}

void validate_entry(const Json& entry, const Json& rules, const SignalSources& sources) {
    fields(entry, {"typeId", "title", "text", "tutorialId"},
           {"sceneId", "entityId", "flagId", "avatarId", "questId", "encounterId", "storyId", "trialId", "requiresEntry"});
    positive(entry.at("typeId"));
    text(entry.at("title"), 64);
    text(entry.at("text"), 512);
    if (!section(section(rules, "onboarding"), "tutorials").contains(key(entry.at("tutorialId"))))
        throw Error("UNKNOWN_TUTORIAL");
    if (!entry.contains("sceneId") && !entry.contains("flagId") && !entry.contains("avatarId") &&
        !entry.contains("questId") && !entry.contains("encounterId") && !entry.contains("storyId") &&
        !entry.contains("trialId")) throw Error("INVALID_CODEX_REQUIREMENT");
    if (entry.contains("sceneId") && !sources.contains("scene.enter", positive(entry.at("sceneId"))))
        throw Error("UNKNOWN_SCENE");
    if (entry.contains("entityId") && (!entry.contains("sceneId") ||
        !section(rules.at("scenes").at(key(entry.at("sceneId"))), "entities").contains(key(entry.at("entityId")))))
        throw Error("UNKNOWN_ENTITY");
    if (entry.contains("flagId") && !sources.contains("scene.flag", positive(entry.at("flagId"))))
        throw Error("UNKNOWN_SCENE_FLAG");
    if (entry.contains("avatarId")) positive(entry.at("avatarId"));
    if (entry.contains("questId") && !sources.contains("quest.claim", positive(entry.at("questId"))))
        throw Error("UNKNOWN_QUEST");
    if (entry.contains("storyId") && !sources.contains("story.claim", positive(entry.at("storyId"))))
        throw Error("UNKNOWN_STORY");
    if (entry.contains("encounterId") && !sources.contains("combat.win", positive(entry.at("encounterId"))))
        throw Error("UNKNOWN_ENCOUNTER");
    if (entry.contains("trialId") && !section(rules, "trials").contains(key(entry.at("trialId"))))
        throw Error("UNKNOWN_TRIAL");
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "journal");
    if (config.empty()) return;
    fields(config, {"entries"}, {"options", "rewards"});
    const auto& entries = section(config, "entries");
    if (entries.empty() || entries.size() > max_entries) throw Error("JOURNAL_LIMIT");
    const SignalSources sources(rules);
    for (const auto& [id, entry] : entries.items()) {
        identifier(id);
        validate_entry(entry, rules, sources);
        std::set<std::string> seen;
        auto current = id;
        while (entries.at(current).contains("requiresEntry")) {
            if (!seen.insert(current).second) throw Error("CODEX_CYCLE");
            current = key(entries.at(current).at("requiresEntry"));
            if (!entries.contains(current)) throw Error("UNKNOWN_CODEX");
        }
    }
    for (const auto& [id, reward] : section(config, "rewards").items()) {
        fields(reward, {"entryId", "items"});
        const auto& entry = section(entries, key(reward.at("entryId")));
        if (entry.empty()) throw Error("UNKNOWN_CODEX");
        if (identifier(id) != entry.at("tutorialId")) throw Error("TUTORIAL_MISMATCH");
        economy::validate_bundle(reward.at("items"), rules);
    }
    std::set<std::string> options;
    for (const auto& [id, option] : section(config, "options").items()) {
        identifier(id);
        fields(option, {"kind", "default"});
        const auto kind = text(option.at("kind"), 32);
        if ((kind != "trialHints" && kind != "hideRead") || !option.at("default").is_boolean() ||
            !options.insert(kind).second) throw Error("INVALID_JOURNAL_OPTION");
    }
}

Json catalog(const Json& rules) {
    return section(rules, "journal");
}

Json marks(const Json& state, const Json& source, std::int64_t now) {
    const auto& config = settings(state, source, now);
    const auto& data = section(state, "journal");
    const auto& facilities = section(state, "facilities");
    if (activity::battle_active(state) || section(state, "hazards").contains("active") ||
        section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        return Json::array();
    for (const auto& [id, option] : section(config, "options").items())
        if (option.at("kind") == "trialHints" &&
            !section(data, "options").value(id, option.at("default").get<bool>())) return Json::array();
    std::set<std::int32_t> points;
    for (const auto& [id, entry] : section(config, "entries").items()) {
        if (!entry.contains("trialId") || section(data, "read").contains(id) || !unlocked(state, config, entry, now, true))
            continue;
        const auto& trial_id = entry.at("trialId");
        const auto& trial = source.at("trials").at(key(trial_id));
        if (trial_available(state, source, trial, trial_id, now)) points.insert(positive(trial.at("pointId")));
    }
    return Json(points);
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "journal.read" && action != "journal.claim" && action != "journal.set") return false;
    const auto& config = settings(state, rules, now);
    if (action == "journal.read") read_entry(state, args, config, now);
    else if (action == "journal.claim") claim(state, args, config, rules, now);
    else set_option(state, args, config, now);
    return true;
}
} // namespace io::xiaohua::domain::journal
