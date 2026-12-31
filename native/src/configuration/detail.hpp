#pragma once

#include <io/xiaohua/configuration/configuration.hpp>

namespace io::xiaohua::configuration::detail {

namespace fs = std::filesystem;
using nlohmann::json;

json read_document(const fs::path& path);
bool valid_import(const fs::path& root, const json& settings);
void fill_defaults(json& settings, bool creating);
std::optional<int> integer(const json& value);

bool blank(std::string_view text);
bool mongo_uri(std::string_view uri);
bool websocket_uri(std::string_view uri);
bool bind_address(std::string_view address);

} // namespace io::xiaohua::configuration::detail
