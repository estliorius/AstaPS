#pragma once
#include "fields.hpp"

#include <map>
#include <set>

namespace io::xiaohua::migration::detail {
using Mapping = std::map<Id, Id>;
struct ProgressMap {
    Mapping quests, achievements, groups;
};

struct ProgressCounts {
    bool quests = false, achievements = false;
    std::size_t completed_quests = 0, unknown_quests = 0, unmapped_quests = 0, unfinished_quests = 0;
    std::size_t accepted_quests = 0, objective_quests = 0;
    std::size_t documents = 0, completed = 0, partial = 0, unknown = 0, revoked = 0;
    std::size_t unmapped = 0, untouched = 0, groups = 0, unmapped_groups = 0;

    void append(Json& report) const;
};

// A zero acceptance time denotes an already completed parent.
struct Quest {
    std::size_t line;
    Id accepted_at;
};
using Quests = std::map<Id, Quest>;
using ChildIds = std::set<std::pair<Id, Id>>;
ProgressMap progress_map(const Json& input, const Json& rules);
void quest(const Json& row, std::size_t line, const Mapping& ids, Quests& goals, ChildIds& seen,
           const Json& rules, ProgressCounts& counts);
void project_quests(Json& world, const Json& rules, const Quests& goals, std::size_t& line);
void achievements(const Json& row, Json& world, const Json& rules, const ProgressMap& ids, ProgressCounts& counts);
} // namespace io::xiaohua::migration::detail
