#pragma once

#include <nlohmann/json.hpp>
#include <string_view>

namespace io::xiaohua::client {

// 仅对本机测试账户执行完整登录。登录会替换该账户的旧会话。
// 返回固定字段的诊断结果，不包含服务端原文、账户或令牌。
[[nodiscard]] nlohmann::json probe(std::string_view edition, std::string_view region,
                                   std::string_view host, int dispatch_port, int game_port,
                                   std::string_view username, std::string_view password,
                                   bool local_kcp = false);

} // namespace io::xiaohua::client
