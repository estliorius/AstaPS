#pragma once
#include "fields.hpp"

#include <map>

namespace io::xiaohua::migration::detail {
struct Delivery {
    enum class Status { inbox, expired, gift };
    Status status;
    Json message;
};

// The item map records independent evidence from the source inventory and
// equipment rules. The Java mail item level alone cannot distinguish gear.
Delivery delivery(const Json& row, const std::map<Id, bool>& equipment, const Json& rules, std::int64_t now);
} // namespace io::xiaohua::migration::detail
