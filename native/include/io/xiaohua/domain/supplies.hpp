#pragma once

#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::supplies {
void validate(const Json& rules);
Json catalog(const Json& rules);
bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool admin);

// A quote uses the same ownership and mastery checks as cooking. The output
// depends on proficiency before this order, never on a client-reported score.
struct CookInfo {
    int item_id, proficiency, mastery;
    bool mastered() const { return proficiency >= mastery; }
};
CookInfo inspect(const Json& state, const Json& args, const Json& rules);
int selected(const Json& state);
} // namespace io::xiaohua::domain::supplies
