#pragma once
#include <io/xiaohua/domain/values.hpp>
#include <sqlite3.h>

namespace io::xiaohua::social::detail {
// Called inside the existing schema transaction and the service lock respectively.
void initialize_visits(sqlite3* db);
domain::Json visit(sqlite3* db, std::int32_t viewer, std::string_view action, const domain::Json& args);
} // namespace io::xiaohua::social::detail
