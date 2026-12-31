#pragma once

#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::domain::combat::intent {
// Forecasts are derived only from the frozen wave, current HP and completed
// turn count. Never read a predicted move or a phase from player input.
void validate(const Json& spec);
void announce(Json& fight);
void verify(const Json& fight, std::size_t index);
std::string_view kind(const Json& enemy);
Json& weakest(Json& members);
} // namespace io::xiaohua::domain::combat::intent
