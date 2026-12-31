#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/activity.hpp>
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

template<class Submit>
storage::Player submit_player(bool needs_idle_room, Submit submit) {
    std::optional<std::int64_t> at;
    if (needs_idle_room) at = timestamp();
    try {
        return submit(at);
    } catch (const storage::RoomOccupied&) {
        throw Error("ROOM_BATTLE_ACTIVE");
    }
}
} // namespace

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
    needs_idle_room_ = needs_idle_room_ || activity::needs_free_room(action);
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
    return submit_player(needs_idle_room_, [&](auto at) {
        if (at) players_.repository_.require_idle_room(player_.uid, *at);
        return std::move(player_);
    });
}

storage::Player Players::Transaction::commit() {
    if (closed_ || !count_) throw Error("TRANSACTION_CLOSED");
    closed_ = true;
    return submit_player(needs_idle_room_, [&](auto at) {
        return players_.repository_.save_player(player_.uid, player_.version, std::move(player_.state), at);
    });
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
    auto edit = [&](Json& state) {
        if (state.empty()) state = initial(uid);
        check_record(state);
        rules_.apply(state, action, args, now, admin);
    };
    return submit_player(activity::needs_free_room(action), [&](auto at) {
        return repository_.update_player(uid, edit, at);
    });
}
} // namespace io::xiaohua::domain
