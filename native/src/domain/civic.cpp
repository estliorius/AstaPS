#include <io/xiaohua/domain/civic.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::domain::civic {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_cities = 32, max_tiers = 32;
constexpr const char* kinds[] = {"stage", "level", "quest", "explore"};

const char* table(std::string_view kind) {
    if (kind == "stage") return "stages";
    if (kind == "level") return "levels";
    if (kind == "quest") return "quests";
    if (kind == "explore") return "explore";
    throw Error("INVALID_CIVIC_KIND");
}

std::string key(const Json& id) { return std::to_string(positive(id)); }

Json definition(const Json& rules, const std::string& city) {
    const auto& cities = section(rules, "civic");
    if (!cities.contains(city)) throw Error("UNKNOWN_CIVIC_CITY");
    auto config = cities.at(city);
    // A published catalog already contains the static landmark list. Story
    // actors shown only during particular stages cannot gate exploration.
    if (config.contains("entityIds")) return config;
    const auto& scenes = section(rules, "scenes");
    if (!scenes.contains(city)) throw Error("UNKNOWN_SCENE");
    auto ids = Json::array();
    for (const auto& [id, entity] : section(scenes.at(city), "entities").items()) {
        if (!entity.contains("storyRole")) ids.push_back(identifier(id));
    }
    config["entityIds"] = std::move(ids);
    return config;
}

void validate_city(const Json& config, const Json& rules) {
    fields(config, {"name", "itemId", "stages", "levels"}, {"quests", "explore"});
    text(config.at("name"), 64);
    positive(config.at("itemId"));
    const auto& quests = section(section(rules, "world"), "quests");
    const auto& stages = section(config, "stages");
    const auto& levels = section(config, "levels");
    const auto& tasks = section(config, "quests");
    const auto& exploration = section(config, "explore");
    if (stages.empty() || levels.empty() || stages.size() > max_tiers || levels.size() > max_tiers ||
        tasks.size() > max_tiers || exploration.size() > max_tiers) throw Error("INVALID_CIVIC_TIERS");
    std::int64_t total = 0;
    auto credit = [&](const Json& tier) {
        economy::validate_bundle(tier.at("rewards"), rules);
        total += positive(tier.at("exp"));
        if (total > INT32_MAX) throw Error("CIVIC_EXP_LIMIT");
    };
    for (std::size_t i = 1; i <= stages.size(); ++i) {
        const auto id = std::to_string(i);
        if (!stages.contains(id)) throw Error("INVALID_CIVIC_TIERS");
        const auto& stage = stages.at(id);
        fields(stage, {"amount", "exp", "rewards"}, {"requiresQuest"});
        positive(stage.at("amount"));
        if (stage.contains("requiresQuest") && !quests.contains(key(stage.at("requiresQuest"))))
            throw Error("UNKNOWN_QUEST");
        credit(stage);
    }
    for (const auto& [id, task] : tasks.items()) {
        identifier(id);
        if (!quests.contains(id)) throw Error("UNKNOWN_QUEST");
        fields(task, {"exp", "rewards"});
        credit(task);
    }
    std::set<int> thresholds;
    for (const auto& [id, threshold] : exploration.items()) {
        identifier(id);
        fields(threshold, {"percent", "exp", "rewards"});
        const auto pct = number(threshold.at("percent"), 1, 100);
        if (!thresholds.insert(static_cast<int>(pct)).second) throw Error("INVALID_CIVIC_TIERS");
        credit(threshold);
    }
    std::int64_t prior = 0;
    for (std::size_t i = 1; i <= levels.size(); ++i) {
        const auto id = std::to_string(i);
        if (!levels.contains(id)) throw Error("INVALID_CIVIC_TIERS");
        const auto& level = levels.at(id);
        fields(level, {"threshold", "rewards"});
        prior = number(level.at("threshold"), prior + 1, total);
        economy::validate_bundle(level.at("rewards"), rules);
    }
}

Json progress(const Json& state, const Json& rules, const std::string& city) {
    const auto& saved = section(state, "civic");
    if (saved.contains(city)) return section(saved, city);
    return {{"definition", definition(rules, city)}, {"stage", 0}, {"paid", 0}, {"exp", 0}, {"level", 0},
            {"claimed", Json::object()}};
}

bool visited(const Json& state, const std::string& city) {
    const auto& scene = section(state, "scene");
    return scene.value("sceneId", 0) == identifier(city) || section(scene, "visited").value(city, false);
}

// Match the area's exploration convention, using the landmarks present
// when the project started so that changing a scene cannot lower its goal.
int explored(const Json& state, const Json& record) {
    const auto& history = section(section(state, "scene"), "entities");
    const auto& ids = record.at("definition").at("entityIds");
    std::size_t count = 1;
    for (const auto& id : ids) if (section(history, key(id)).contains("usedAt")) ++count;
    return static_cast<int>(100 * count / (1 + ids.size()));
}

bool completed(const Json& state, const std::string& quest) {
    return section(section(section(state, "world"), "quests"), quest).contains("completedAt");
}

bool earned(const Json& state, const Json& record, std::string_view kind, const std::string& id,
            const Json& tier, int percent) {
    if (kind == "stage") return identifier(id) <= number(record.at("stage"));
    if (kind == "level") return identifier(id) <= number(record.at("level"));
    if (kind == "quest") return completed(state, id);
    return percent >= positive(tier.at("percent"));
}

void credit(Json& record, const Json& tier) {
    const auto exp = positive(tier.at("exp"));
    const auto total = number(record.at("exp"), 0, INT32_MAX - exp) + exp;
    record["exp"] = total;
    const auto& levels = record.at("definition").at("levels");
    auto level = number(record.at("level"), 0, levels.size());
    while (level < static_cast<std::int64_t>(levels.size()) &&
           total >= positive(levels.at(std::to_string(level + 1)).at("threshold"))) ++level;
    record["level"] = level;
}

void contribute(Json& state, Json& record, const Json& args) {
    const auto& scene = section(state, "scene");
    if (!scene.contains("sceneId") || scene.at("sceneId") != args.at("cityId")) throw Error("WRONG_SCENE");
    const auto& config = record.at("definition");
    const auto& stages = config.at("stages");
    const auto next = number(record.at("stage"), 0, stages.size()) + 1;
    if (!stages.contains(std::to_string(next))) throw Error("CIVIC_COMPLETE");
    const auto& stage = stages.at(std::to_string(next));
    if (stage.contains("requiresQuest") && !completed(state, key(stage.at("requiresQuest"))))
        throw Error("PREREQUISITE_NOT_MET");
    const auto cost = positive(stage.at("amount"));
    const auto paid = number(record.at("paid"), 0, cost - 1);
    const auto amount = args.contains("count") ? positive(args.at("count")) : cost - paid;
    if (amount > cost - paid) throw Error("CIVIC_OVERPAY");
    if (paid + amount == cost) {
        record["stage"] = next;
        record["paid"] = 0;
        credit(record, stage);
    } else record["paid"] = paid + amount;
    economy::consume(state, {{key(config.at("itemId")), amount}});
}

void claim(Json& state, Json& record, const Json& args, const Json& rules, std::int64_t now) {
    if (!visited(state, key(args.at("cityId")))) throw Error("SCENE_NOT_VISITED");
    const auto kind = text(args.at("kind"), 16);
    const auto id = key(args.at("id"));
    const auto& list = section(record.at("definition"), table(kind));
    if (!list.contains(id)) throw Error("UNKNOWN_CIVIC_REWARD");
    auto& claimed = record.at("claimed");
    if (section(claimed, kind).contains(id)) throw Error("REWARD_ALREADY_CLAIMED");
    const auto& tier = list.at(id);
    const auto percent = kind == "explore" ? explored(state, record) : 0;
    if (!earned(state, record, kind, id, tier, percent)) throw Error("REWARD_NOT_READY");
    if (kind == "quest" || kind == "explore") credit(record, tier);
    claimed[kind][id] = now;
    economy::grant(state, tier.at("rewards"), rules);
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& cities = section(rules, "civic");
    if (cities.size() > max_cities) throw Error("TOO_MANY_CITIES");
    for (const auto& [id, city] : cities.items()) {
        identifier(id);
        validate_city(city, rules);
        if (definition(rules, id).dump().size() > 16 * 1024) throw Error("CIVIC_TOO_LARGE");
    }
}

Json catalog(const Json& rules) {
    Json out = Json::object();
    for (const auto& [id, city] : section(rules, "civic").items()) out[id] = definition(rules, id);
    return out;
}

Json inspect(const Json& state, const Json& rules, std::int32_t city) {
    const auto id = std::to_string(city);
    auto view = progress(state, rules, id);
    const bool open = visited(state, id);
    view["visited"] = open;
    const auto percent = open ? explored(state, view) : 0;
    view["percent"] = percent;
    for (const auto* kind : kinds) {
        auto& ready = view["ready"][kind] = Json::array();
        const auto& claimed = section(view.at("claimed"), kind);
        for (const auto& [tier, data] : section(view.at("definition"), table(kind)).items()) {
            if (open && !claimed.contains(tier) && earned(state, view, kind, tier, data, percent))
                ready.push_back(identifier(tier));
        }
    }
    return view;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "civic.offer" && action != "civic.claim") return false;
    if (action == "civic.offer") fields(args, {"cityId"}, {"count"});
    else fields(args, {"cityId", "kind", "id"});
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto city = key(args.at("cityId"));
    const auto& saved = section(state, "civic");
    if (!saved.contains(city) && saved.size() >= max_cities) throw Error("HISTORY_FULL");
    auto record = progress(state, rules, city);
    if (now < number(record.value("lastAt", Json(0)), 0, last_second) ||
        now < number(section(state, "scene").value("lastAt", Json(0)), 0, last_second)) throw Error("CLOCK_ROLLBACK");
    record["lastAt"] = now;
    if (action == "civic.offer") contribute(state, record, args);
    else claim(state, record, args, rules, now);
    state["civic"][city] = std::move(record);
    return true;
}
} // namespace io::xiaohua::domain::civic
