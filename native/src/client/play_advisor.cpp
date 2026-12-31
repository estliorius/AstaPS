#include "play_commands.hpp"
#include <io/xiaohua/support/json.hpp>

namespace io::xiaohua::client::detail::commands {
namespace {
using Num = std::int64_t;
constexpr std::size_t max_items = 32;

Num integer_field(const Json& value, Num min = 1, Num max = INT32_MAX) {
    require(value.is_number_unsigned() && value >= min && value <= max, "INVALID_ADVICE");
    return value.get<Num>();
}

bool flag(const Json& row, const char* key) {
    require(row.at(key).is_boolean(), "INVALID_ADVICE");
    return row.at(key).get<bool>();
}

const Json& list(const Json& row, const char* key, std::size_t cap) {
    const auto& items = row.at(key);
    require(items.is_array() && items.size() <= cap, "INVALID_ADVICE");
    return items;
}

const char* reason(const Json& value, bool training) {
    if (value == "") return "";
    if (training) {
        for (const auto* code : {"TRAINING_REQUIREMENTS", "INSUFFICIENT_ITEMS", "SKILL_LIMIT",
                                 "INCOMPATIBLE_TALENTS", "TALENT_ALREADY_UNLOCKED", "ADVISOR_CAP"})
            if (value == code) return code;
    } else {
        for (const auto* code : {"NO_RECOMMENDATION", "ADVISOR_UNCHANGED", "BATTLE_IN_PROGRESS", "WATER_ACTIVE"})
            if (value == code) return code;
    }
    throw Failure{"INVALID_ADVICE"};
}

Json training(const Json& row, bool skill) {
    const auto* why = reason(row.at("reason"), true);
    require(flag(row, "ready") == !*why, "INVALID_ADVICE");
    Json result{{"ready", !*why}, {"reason", why}, {"cost", Json::object()},
                {"minLevel", integer_field(row.at("minLevel"))},
                {"minPromoteLevel", integer_field(row.at("minPromoteLevel"), 0)}};
    for (const auto* key : {"attackGain", "hpGain", "defenseGain"}) result[key] = integer_field(row.at(key), 0);
    if (skill) {
        const auto old = integer_field(row.at("oldLevel"), 1, 255);
        require(integer_field(row.at("nextLevel"), 2, 256) == old + 1, "INVALID_ADVICE");
        result.update({{"skillId", integer_field(row.at("skillId"))}, {"oldLevel", old}, {"nextLevel", old + 1}});
    } else result["talentId"] = integer_field(row.at("talentId"));
    const auto& cost = row.at("cost");
    require(cost.is_object() && cost.size() <= 64, "ADVISOR_LIMIT");
    for (const auto& [id, count] : cost.items()) {
        std::int32_t item{};
        const auto end = id.data() + id.size();
        const auto [pos, ec] = std::from_chars(id.data(), end, item);
        require(ec == std::errc{} && pos == end && item > 0 && std::to_string(item) == id, "INVALID_ADVICE");
        result["cost"][id] = integer_field(count);
    }
    return result;
}

Json project(const Json& source) {
    const auto* why = reason(source.at("reason"), false);
    require(flag(source, "canWear") == !*why, "INVALID_ADVICE");
    Json result{{"avatarId", integer_field(source.at("avatarId"))}, {"level", integer_field(source.at("level"))},
                {"promoteLevel", integer_field(source.at("promoteLevel"), 0, 255)},
                {"reason", why}, {"canWear", !*why}, {"changes", Json::array()}, {"ids", Json::array()},
                {"weapons", Json::array()}, {"skills", Json::array()}};
    for (const auto* key : {"maxHp", "attack", "defense", "gear"}) {
        const auto before = integer_field(source.at("current").at(key), 0);
        const auto after = integer_field(source.at("projected").at(key), 0);
        const auto& delta = source.at("delta").at(key);
        require(delta.is_number_integer() && delta == after - before, "INVALID_ADVICE");
        result["current"][key] = before;
        result["projected"][key] = after;
        result["delta"][key] = after - before;
    }
    const auto& ids = list(source, "ids", max_items);
    const auto& changes = list(source, "changes", max_items);
    require(ids.size() == changes.size(), "INVALID_ADVICE");
    std::set<Num> instances, item_types, skills;
    Num previous = 0;
    bool modified = false;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& row = changes.at(i);
        const auto slot = integer_field(row.at("slot"));
        const auto before = integer_field(row.at("before"), 0);
        const auto id = integer_field(ids.at(i)), item = integer_field(row.at("itemId"));
        const auto locked = flag(row, "locked"), favorite = flag(row, "favorite");
        require(slot > previous && instances.insert(id).second && integer_field(row.at("id")) == id &&
                flag(row, "changed") == (before != id) && (before == id || (!locked && !favorite)), "INVALID_ADVICE");
        modified = modified || before != id;
        previous = slot;
        item_types.insert(item);
        result["ids"].push_back(id);
        result["changes"].push_back({{"slot", slot}, {"before", before}, {"id", id}, {"itemId", item},
            {"level", integer_field(row.at("level"))}, {"promotion", integer_field(row.at("promotion"), 0)},
            {"refinement", integer_field(row.at("refinement"), 0)}, {"locked", locked},
            {"favorite", favorite}, {"changed", before != id}});
    }
    require(*why || modified, "INVALID_ADVICE");
    for (const auto& id : list(source, "weapons", max_items)) {
        const auto type = integer_field(id);
        require(item_types.contains(type), "INVALID_ADVICE");
        result["weapons"].push_back(type);
    }
    for (const auto& row : list(source, "skills", 128)) {
        require(skills.insert(integer_field(row.at("skillId"))).second, "INVALID_ADVICE");
        result["skills"].push_back(training(row, true));
    }
    if (source.contains("talent")) result["talent"] = training(source.at("talent"), false);
    return result;
}
} // namespace

Command equipment(const std::vector<std::string>& words) {
    const auto& name = words.front();
    if (name == "advisor" && words.size() == 2)
        return {name, "advisor", {{"avatarId", integer(words.at(1))}}, false, false};
    if (name == "advisor.wear" && words.size() >= 3 && words.size() <= max_items + 2) {
        auto ids = Json::array();
        std::set<int> seen;
        for (std::size_t i = 2; i < words.size(); ++i) {
            const auto id = integer(words[i]);
            if (!seen.insert(id).second) invalid();
            ids.push_back(id);
        }
        return {name, "advisor.wear", {{"avatarId", integer(words.at(1))}, {"ids", std::move(ids)}}};
    }
    invalid();
}

Json advice_view(const Command& cmd, std::uint32_t uid, std::int64_t revision, const AdvisorRead& read) {
    try {
        const auto avatar = cmd.args.at("avatarId").get<std::int32_t>();
        const auto reply = read(avatar);
        const auto doc = support::document(reply.body, 4 * protocol::max_body_bytes);
        require(reply.status == 200 && doc.at("retcode").is_number_integer() && doc.at("retcode") == 0);
        const auto& data = doc.at("data");
        require(integer_field(data.at("uid")) == uid, "PLAYER_UID_MISMATCH");
        require(reply.revision && *reply.revision >= 0 && data.at("version").is_number_unsigned() &&
                data.at("version") == *reply.revision, "INVALID_REVISION");
        if (revision != *reply.revision) throw Rejected{"VERSION_CHANGED", true};
        require(integer_field(data.at("advice").at("avatarId")) == avatar, "INVALID_ADVICE");
        return project(data.at("advice"));
    } catch (const Failure& failure) {
        if (std::string_view(failure.code) == "UNAUTHORIZED") throw;
        throw Rejected{failure.code};
    } catch (const Json::exception&) {
        throw Rejected{"INVALID_ADVICE"};
    } catch (const std::invalid_argument&) {
        throw Rejected{"INVALID_ADVICE"};
    }
}

Json verify_worn(const Command& cmd, const Json& state) {
    const auto& inventory = state.at("equipment").at("items");
    const auto& ids = cmd.args.at("ids");
    require(inventory.is_object());
    std::size_t count = 0;
    for (const auto& item : inventory)
        if (integer_field(item.at("avatarId"), 0) == cmd.args.at("avatarId")) ++count;
    require(count == ids.size());
    for (const auto& id : ids)
        require(inventory.at(std::to_string(id.get<Num>())).at("avatarId") == cmd.args.at("avatarId"));
    return cmd.args;
}
} // namespace io::xiaohua::client::detail::commands
