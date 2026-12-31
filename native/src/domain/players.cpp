#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <io/xiaohua/domain/markers.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/world.hpp>
#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/progression.hpp>
#include <io/xiaohua/domain/expeditions.hpp>
#include <io/xiaohua/domain/training.hpp>

#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/stories.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/navigation.hpp>
#include <io/xiaohua/domain/seasons.hpp>
#include <io/xiaohua/domain/housing.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/tower.hpp>
#include <chrono>

namespace io::xiaohua::domain {
namespace {

Json initial(std::int32_t uid) {
    return {{"schema", 1},
            {"profile", {{"nickname", "Player" + std::to_string(uid)}, {"signature", ""},
                         {"level", 1}, {"avatarId", 0}, {"nameCard", 0}}},
            {"inventory", Json::object()}, {"mail", Json::array()}};
}

void check_record(const Json& state) {
    if (!state.is_object() || state.value("schema", 0) != 1 ||
        !state.at("profile").is_object() || !state.at("inventory").is_object() || !state.at("mail").is_array()) {
        throw Error("INCOMPATIBLE_PLAYER_RECORD");
    }
}

std::int64_t timestamp() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

// Convert successful legacy actions into the same trusted inputs used by
// the scene interpreter. No generic "progress" endpoint can forge a signal.
void progress(Json& state, std::string_view action, const Json& args, const Json& rules,
              std::int64_t now, Signals& signals) {
    if (action == "shop.buy" || action == "craft" || action == "item.use")
        signals.push_back({std::string(action), positive(args.at("id")), positive(args.value("count", Json(1)))});
    else if (action == "daily.claim") signals.push_back({"daily.claim", 1});
    else if (action == "quest.claim") signals.push_back({"quest.claim", positive(args.at("questId"))});
    else if (action == "achievement.claim")
        signals.push_back({"achievement.claim", positive(args.at("achievementId"))});
    else if (action == "waypoint.teleport") signals.push_back({"waypoint.teleport", positive(args.at("pointId"))});

    const auto original = signals.size();
    for (std::size_t i = 0; i < original; ++i) {
        if (signals[i].type == "combat.win" || signals[i].type == "dungeon.clear") {
            // The interpreter may append a flag event and reallocate the array.
            const auto trigger = signals[i];
            scenes::react(state, trigger, rules, now, signals);
        }
    }
    if (!signals.empty()) {
        stories::after(state, signals, rules, now);
        seasons::after(state, signals, rules, now);
    }
}
} // namespace

Rules::Rules(Json data) : data_(std::move(data)), events_(data_) {
    for (const auto& [key, value] : data_.items()) {
        if (key != "economy" && key != "world" && key != "production" && key != "events" &&
            key != "equipment" && key != "progression" && key != "expeditions" && key != "training" &&
            key != "scenes" && key != "combat" && key != "stories" && key != "navigation" && key != "seasons" && key != "housing" && key != "gear" && key != "tower" && key != "dungeons")
            throw Error("UNKNOWN_RULE_SECTION");
    }
    economy::validate(data_);
    world::validate(data_);
    production::validate(data_);
    expeditions::validate(data_);
    equipment::validate(data_);
    progression::validate(data_);
    training::validate(data_);
    combat::validate(data_);
    scenes::validate(data_);
    dungeons::validate(data_);
    stories::validate(data_);
    tower::validate(data_);
    gear::validate(data_);
    housing::validate(data_);
    seasons::validate(data_);
    navigation::validate(data_);
}

void Rules::apply(Json& state, std::string_view action, const Json& args, std::int64_t now, bool admin) const {
    if (!args.is_object() || action.empty() || action.size() > 64) throw Error("INVALID_ACTION");
    Signals signals;
    if (!profile::apply(state, action, args, admin) && !economy::apply(state, action, args, data_, now, admin)
        && !markers::apply(state, action, args)
        && !world::apply(state, action, args, data_, now, admin)
        && !scenes::apply(state, action, args, data_, now, admin, signals)
        && !combat::apply(state, action, args, data_, now, admin, signals)
        && !stories::apply(state, action, args, data_, now, admin)
        && !navigation::apply(state, action, args, data_, now, admin)
        && !seasons::apply(state, action, args, data_, now, admin)
        && !housing::apply(state, action, args, data_, now, admin)
        && !gear::apply(state, action, args, data_, now, admin)
        && !tower::apply(state, action, args, data_, now, admin, signals)
        && !dungeons::apply(state, action, args, data_)
        && !production::apply(state, action, args, data_, now, admin)
        && !expeditions::apply(state, action, args, data_, now)
        && !equipment::apply(state, action, args, data_, now, admin)
        && !training::apply(state, action, args, data_, admin)
        && !progression::apply(state, action, args, data_, now, admin)) {
        throw Error("UNKNOWN_ACTION");
    }
    if (!admin) {
        events_.after(state, action, args, data_, now);
        progress(state, action, args, data_, now, signals);
    }
}

void Rules::clear_dungeon(Json& state, std::int32_t id, const Json& definition, std::int64_t room_id,
                          std::int64_t attempt, std::int32_t turns, std::int64_t now) const {
    dungeons::settle(state, id, definition, room_id, attempt, turns, data_, now);
    Signals signals{{"dungeon.clear", id}};
    progress(state, {}, Json::object(), data_, now, signals);
}

Json Rules::catalog() const {
    return {{"economy", economy::catalog(data_)}, {"world", world::catalog(data_)},
            {"expeditions", expeditions::catalog(data_)},
            {"navigation", navigation::catalog(data_)},
            {"seasons", seasons::catalog(data_)},
            {"housing", housing::catalog(data_)},
            {"gear", gear::catalog(data_)},
            {"tower", tower::catalog(data_)},
            {"combat", combat::catalog(data_)}, {"scenes", scenes::catalog(data_)},
            {"stories", stories::catalog(data_)}, {"dungeons", dungeons::catalog(data_)},
            {"production", production::catalog(data_)}, {"equipment", equipment::catalog(data_)},
            {"progression", progression::catalog(data_)}, {"training", training::catalog(data_)}};
}

Players::Players(storage::Repository& repository, Json rules)
    : Players(repository, Rules(std::move(rules))) {}

Players::Players(storage::Repository& repository, Rules rules)
    : repository_(repository), rules_(std::move(rules)), catalog_(rules_.catalog()) {}

storage::Player Players::get(std::int32_t uid) const {
    if (auto record = repository_.load_player(uid)) {
        check_record(record->state);
        return std::move(*record);
    }
    if (!repository_.find_by_uid(uid)) throw std::out_of_range("unknown player");
    return {uid, 0, initial(uid)};
}

Players::Transaction::Transaction(Players& players, std::int32_t uid, std::int64_t revision)
    : players_(players), player_(players.get(uid)), now_(timestamp()) {
    if (player_.version != revision) throw storage::Conflict("stale version");
}

const Json& Players::Transaction::apply(std::string_view action, const Json& args) {
    if (closed_) throw Error("TRANSACTION_CLOSED");
    closed_ = true;
    if (++count_ > 32) throw Error("INVALID_BATCH");
    players_.rules_.apply(player_.state, action, args, now_, false);
    closed_ = false;
    return state();
}

const Json& Players::Transaction::apply_many(std::string_view action, const Json& args_array) {
    if (!args_array.is_array() || args_array.empty() || args_array.size() > 32) {
        closed_ = true;
        throw Error("INVALID_BATCH");
    }
    for (const auto& args : args_array) apply(action, args);
    return state();
}

storage::Player Players::Transaction::preview() {
    if (closed_ || !count_) throw Error("TRANSACTION_CLOSED");
    closed_ = true;
    return std::move(player_);
}

storage::Player Players::Transaction::commit() {
    if (closed_ || !count_) throw Error("TRANSACTION_CLOSED");
    closed_ = true;
    return players_.repository_.save_player(player_.uid, player_.version, std::move(player_.state));
}

storage::Player Players::execute(std::int32_t uid, std::string_view action, const Json& args,
                                 std::optional<std::int64_t> revision) {
    if (!revision) return apply(uid, action, args, false);
    Transaction transaction(*this, uid, *revision);
    transaction.apply(action, args);
    return transaction.commit();
}

storage::Player Players::execute_many(std::int32_t uid, std::string_view action, const Json& args_array,
                                      std::int64_t revision) {
    Transaction transaction(*this, uid, revision);
    transaction.apply_many(action, args_array);
    return transaction.commit();
}

storage::Player Players::administer(std::int32_t uid, std::string_view action, const Json& args) {
    return apply(uid, action, args, true);
}

storage::Player Players::apply(std::int32_t uid, std::string_view action, const Json& args, bool admin) {
    const auto now = timestamp();
    return repository_.update_player(uid, [&](Json& state) {
        if (state.empty()) state = initial(uid);
        check_record(state);
        rules_.apply(state, action, args, now, admin);
    });
}
} // namespace io::xiaohua::domain
