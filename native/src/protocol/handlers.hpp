#pragma once

#include <io/xiaohua/protocol/dispatcher.hpp>
#include <chrono>

namespace io::xiaohua::protocol::handlers {
using domain::Error;
using domain::Json;
using domain::identifier;
using domain::positive;
using std::string_view;

inline std::int64_t milliseconds_now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// Proto3 omits zero-valued fields. Never narrow an unsigned wire ID to a
// signed player ID before validating the domain range.
inline std::int32_t id(const Json& data, string_view key) {
    return positive(data.value(key, Json(0)));
}

inline const Json& section(const Json& data, string_view key) {
    static const auto empty = Json::object();
    const auto it = data.find(key);
    return it == data.end() ? empty : *it;
}

inline const Json& batch(const Json& data, string_view key) {
    const auto& list = section(data, key);
    if (!list.is_array() || list.empty() || list.size() > 32) throw Error("INVALID_BATCH");
    return list;
}

struct Context {
    const Registry& registry;
    domain::Players& players;
    std::int32_t uid;
    std::optional<std::int64_t> expected;
    string_view request;
    const Json& in;
    std::optional<std::int64_t> version;

    // A single request or a bounded packet bundle borrows its dispatcher's
    // private transaction. Only the dispatcher may commit it.
    domain::Players::Transaction* transaction;

    std::int64_t now() const {
        return transaction ? transaction->now() : milliseconds_now() / 1000;
    }

    void self(string_view field) const {
        if (in.contains(field) && in.at(field) != uid) throw Error("UID_MISMATCH");
    }

    std::optional<storage::Player> snapshot;

    const Json& read() {
        if (transaction) return transaction->state();
        if (!snapshot) snapshot = players.get(uid);
        version = snapshot->version;
        return snapshot->state;
    }

    const Json& change(string_view action, const Json& args) {
        if (!transaction) throw Error("REVISION_REQUIRED");
        return args.is_array() ? transaction->apply_many(action, args) : transaction->apply(action, args);
    }
};

inline Json item_list(const Json& items, std::int64_t multiplier = 1, const char* quantity = "count") {
    Json result = Json::array();
    for (const auto& [key, units] : items.items()) {
        const auto total = positive(units) * multiplier;
        if (total > INT32_MAX) throw Error("ITEM_COUNT_OVERFLOW");
        result.push_back({{"item_id", identifier(key)}, {quantity, total}});
    }
    return result;
}

Json avatar_view(const Json& member, int avatar, const Json& gear);
Json expedition_overview(Context& ctx);
Json expedition_start(Context& ctx);
Json expedition_recall(Context& ctx);
Json expedition_claim(Context& ctx);
bool read_markers(const Json& input);
Json markers(Context& ctx);
Json appearance(Context& ctx);
Json profile(Context& ctx);
Json edit_profile(Context& ctx);
Json cosmetics(Context& ctx);
Json select_cosmetic(Context& ctx);
Json showcase(Context& ctx);
Json get_emoji(Context& ctx);
Json set_emoji(Context& ctx);
Json get_compounds(Context& ctx);
Json start_compound(Context& ctx);
Json take_compound(Context& ctx);
Json start_forge(Context& ctx);
Json forge_queue(Context& ctx);
Json settle_forge(Context& ctx);
Json avatar_upgrade(Context& ctx);
Json avatar_promote(Context& ctx);
Json avatar_skill(Context& ctx);
Json avatar_talent(Context& ctx);
Json friendship_reward(Context& ctx);
Json level_reward(Context& ctx);
Json equip(Context& ctx);
Json equip_batch(Context& ctx);
Json equip_preview(Context& ctx);
Json unequip(Context& ctx);
Json lock_equipment(Context& ctx);
Json enhance(Context& ctx);
} // namespace io::xiaohua::protocol::handlers
