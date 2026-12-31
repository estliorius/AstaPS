#pragma once

#include <io/xiaohua/domain/events.hpp>
#include <io/xiaohua/storage/storage.hpp>

namespace io::xiaohua::domain {

// Build a validated, immutable set of rules before opening any storage. Keep
// the event index and the document it describes together across every retry.
class Rules {
public:
    explicit Rules(Json data);
    Json catalog() const;
    void apply(Json& state, std::string_view action, const Json& args, std::int64_t now, bool admin) const;

private:
    Json data_;
    events::Events events_;
};

class Players {
public:
    explicit Players(storage::Repository& repository, Json rules = Json::object());
    Players(storage::Repository& repository, Rules rules);
    // A missing record for an existing account has version 0 until the first mutation.
    storage::Player get(std::int32_t uid) const;

    // A supplied revision is a compare-and-swap. Administrative methods must
    // never be exposed to a player connection.
    storage::Player execute(std::int32_t uid, std::string_view action, const Json& args,
                            std::optional<std::int64_t> revision = std::nullopt);
    storage::Player execute_many(std::int32_t uid, std::string_view action, const Json& args_array,
                                 std::int64_t revision);
    storage::Player administer(std::int32_t uid, std::string_view action, const Json& args);
    Json catalog() const;

private:
    storage::Player apply(std::int32_t uid, std::string_view action, const Json& args,
                          std::optional<std::int64_t> revision, bool admin);
    storage::Repository& repository_;
    const Rules rules_;
};
} // namespace io::xiaohua::domain
