#pragma once

#include <chrono>
#include <string_view>

namespace io::xiaohua::protocol::entry {
// Local routes only. A channel locates a named group of endpoints and
// never grants access to an account or changes its permissions.
constexpr char application[] = "io.xiaohua.astaps";
constexpr auto lifetime = std::chrono::seconds(30);
constexpr unsigned channel(std::string_view edition) {
    return edition == "OS" ? 1U : (edition == "CN" ? 2U : 0U);
}
constexpr const char* profile(unsigned id) {
    return id == channel("OS") ? "OS" : (id == channel("CN") ? "CN" : "");
}
} // namespace io::xiaohua::protocol::entry
