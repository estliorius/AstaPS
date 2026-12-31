#pragma once
#include "social.hpp"

namespace io::xiaohua::protocol::visits {
using Json = nlohmann::json;
using User = std::int32_t;
Json configure(social::Service&, User, const Json&);
Json decide(social::Service&, User, const Json&);
Json kick(social::Service&, User, const Json&);
Json request(social::Service&, User, const Json&);
} // namespace io::xiaohua::protocol::visits
