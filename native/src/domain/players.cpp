#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/world.hpp>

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

void apply_one(Json& state, std::string_view action, const Json& args, const Json& rules,
               std::int64_t now, bool admin) {
    if (!args.is_object() || action.empty() || action.size() > 64) throw Error("INVALID_ACTION");
    if (!profile(state, action, args, admin) && !economy::apply(state, action, args, rules, now, admin)
        && !world::apply(state, action, args, rules, now, admin)) {
        throw Error("UNKNOWN_ACTION");
    }
}

} // namespace

Players::Players(storage::Repository& repository, Json rules) : repository_(repository), rules_(std::move(rules)) {
    if (!rules_.is_object()) throw Error("INVALID_RULES");
    economy::validate(rules_);
    world::validate(rules_);
}

storage::Player Players::get(std::int32_t uid) const {
    if (auto record = repository_.load_player(uid)) {
        check_record(record->state);
        return std::move(*record);
    }
    if (!repository_.find_by_uid(uid)) throw std::out_of_range("unknown player");
    return {uid, 0, initial(uid)};
}

storage::Player Players::execute(std::int32_t uid, std::string_view action, const Json& args,
                                 std::optional<std::int64_t> revision) {
    return apply(uid, action, args, revision, false);
}

storage::Player Players::execute_many(std::int32_t uid, std::string_view action, const Json& args_array,
                                       std::int64_t revision) {
    if (!args_array.is_array() || args_array.empty() || args_array.size() > 32) throw Error("INVALID_BATCH");
    auto player = get(uid);
    if (player.version != revision) throw storage::Conflict("stale version");
    const auto now = timestamp();
    for (const auto& args : args_array) apply_one(player.state, action, args, rules_, now, false);
    return repository_.save_player(uid, revision, player.state);
}

storage::Player Players::administer(std::int32_t uid, std::string_view action, const Json& args) {
    return apply(uid, action, args, std::nullopt, true);
}

storage::Player Players::apply(std::int32_t uid, std::string_view action, const Json& args,
                               std::optional<std::int64_t> revision, bool admin) {
    const auto now = timestamp();
    auto edit = [&](Json& state) {
        if (state.empty()) state = initial(uid);
        check_record(state);
        apply_one(state, action, args, rules_, now, admin);
    };
    if (!revision) return repository_.update_player(uid, edit);
    // Do not retry a client-supplied revision. A retry must never spend twice.
    auto player = get(uid);
    if (player.version != *revision) throw storage::Conflict("stale version");
    edit(player.state);
    return repository_.save_player(uid, player.version, player.state);
}

Json Players::catalog() const {
    return {{"economy", economy::catalog(rules_)}, {"world", world::catalog(rules_)}};
}
} // namespace io::xiaohua::domain
