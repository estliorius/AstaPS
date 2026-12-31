#pragma once

#include <io/xiaohua/domain/rule_data.hpp>

#include <map>
#include <set>
#include <vector>

namespace io::xiaohua::domain {

// Only validated domain transitions produce these. They are local to a single
// staged action and are never populated by deserializing a client request.
struct Signal {
    std::string type;
    std::int32_t id;
    std::int32_t amount = 1;
};

using Signals = std::vector<Signal>;

// Index sources once while checking definitions. Scene markers are identified
// by their producing steps. A reference in a condition cannot create a marker.
class SignalSources {
public:
    explicit SignalSources(const Json& rules);

    bool known(std::string_view signal) const { return ids_.contains(signal); }
    bool contains(std::string_view signal, std::int32_t id) const {
        const auto it = ids_.find(signal);
        return it != ids_.end() && it->second.contains(id);
    }
    bool once(std::string_view signal, std::int32_t id) const;

private:
    void add(std::string_view signal, const Json& table);
    void flags(const Json& steps);
    std::map<std::string_view, std::set<std::int32_t>> ids_{
        {"daily.claim", {}}, {"scene.interact", {}}, {"scene.flag", {}}, {"waypoint.teleport", {}}};
    std::set<std::int32_t> single_entities_;
};

} // namespace io::xiaohua::domain
