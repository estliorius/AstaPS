#pragma once

#include <io/xiaohua/domain/values.hpp>

#include <compare>
#include <map>
#include <set>

namespace io::xiaohua::domain::events {

class Events {
public:
    explicit Events(const Json& rules);

    // Called once inside the player transaction, after a successful player action.
    void after(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) const;

private:
    struct Goal {
        bool quest;
        std::int32_t id;
        auto operator<=>(const Goal&) const = default;
    };

    struct Bindings {
        std::string_view id_field;
        bool trade;
        // Zero matches every source ID. Other keys match a single ID.
        std::map<std::int32_t, std::set<Goal>> by_id;
    };

    std::map<std::string, Bindings, std::less<>> index_;
};

} // namespace io::xiaohua::domain::events
