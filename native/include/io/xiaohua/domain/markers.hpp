#pragma once
#include <io/xiaohua/domain/values.hpp>

namespace io::xiaohua::domain::markers {
bool apply(Json& state, std::string_view action, const Json& args);
}
