#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/world.hpp>
#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/progression.hpp>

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

bool profile(Json& state, std::string_view action, const Json& args, bool admin) {
    auto& fields = state.at("profile");
    if (action == "profile.update" && !args.empty()) {
        for (const auto& [key, value] : args.items()) {
            if (key == "nickname") fields[key] = text(value, 16);
            else if (key == "signature") fields[key] = text(value, 140, true);
            else if (key == "level" && admin) fields[key] = number(value, 1, 255);
            else if ((key == "avatarId" || key == "nameCard") && admin) fields[key] = positive(value);
            else throw Error("UNSUPPORTED_PROFILE_FIELD");
        }
        return true;
    }
    if (action == "profile.birthday") {
        if (fields.contains("birthday") && !admin) throw Error("BIRTHDAY_ALREADY_SET");
        const auto m = static_cast<unsigned>(number(args.at("month"), 1, 12));
        const auto d = static_cast<unsigned>(number(args.at("day"), 1, 31));
        if (!std::chrono::month_day(std::chrono::month(m), std::chrono::day(d)).ok()) {
            throw Error("INVALID_BIRTHDAY");
        }
        fields["birthday"] = {{"month", m}, {"day", d}};
        return true;
    }
    return false;
}

std::int64_t timestamp() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

Rules::Rules(Json data) : data_(std::move(data)), events_(data_) {
    for (const auto& [key, value] : data_.items()) {
        if (key != "economy" && key != "world" && key != "production" && key != "events" &&
            key != "equipment" && key != "progression") throw Error("UNKNOWN_RULE_SECTION");
    }
    economy::validate(data_);
    world::validate(data_);
    production::validate(data_);
    equipment::validate(data_);
    progression::validate(data_);
}

void Rules::apply(Json& state, std::string_view action, const Json& args, std::int64_t now, bool admin) const {
    if (!args.is_object() || action.empty() || action.size() > 64) throw Error("INVALID_ACTION");
    if (!profile(state, action, args, admin) && !economy::apply(state, action, args, data_, now, admin)
        && !world::apply(state, action, args, data_, now, admin)
        && !production::apply(state, action, args, data_, now, admin)
        && !equipment::apply(state, action, args, data_, now, admin)
        && !progression::apply(state, action, args, data_, now, admin)) {
        throw Error("UNKNOWN_ACTION");
    }
    if (!admin) events_.after(state, action, args, data_, now);
}

Json Rules::catalog() const {
    return {{"economy", economy::catalog(data_)}, {"world", world::catalog(data_)},
            {"production", production::catalog(data_)}, {"equipment", equipment::catalog(data_)},
            {"progression", progression::catalog(data_)}};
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

storage::Player Players::Transaction::commit() {
    if (closed_ || !count_) throw Error("TRANSACTION_CLOSED");
    closed_ = true;
    return players_.repository_.save_player(player_.uid, player_.version, player_.state);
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
