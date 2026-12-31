#pragma once
#include <io/xiaohua/server/settings.hpp>
#include <functional>

namespace io::xiaohua::server {
// Blocks until shutdown, a requested restart (75), or a service failure (1).
int run(Settings options, const std::function<bool()>& interrupted);
} // namespace io::xiaohua::server
