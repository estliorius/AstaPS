#pragma once

#include <nlohmann/json.hpp>
#include <functional>
#include <iosfwd>
#include <string>
#include <string_view>

namespace io::xiaohua::client {

// A remote login always uses verified HTTPS on both endpoints. The
// caller chooses the hosts to trust, never a redirect or discovery reply.
struct Tls {
    bool enabled = false;
    std::string game_host;
    std::string ca_file;
};

// 登录会替换该账户的旧会话。
// 返回固定字段的诊断结果，不包含服务端原文、账户或令牌。
[[nodiscard]] nlohmann::json probe(std::string_view edition, std::string_view region,
                                   std::string_view host, int dispatch_port, int game_port,
                                   std::string_view username, std::string_view password,
                                   bool local_kcp = false, const Tls& tls = {});

// 同一账号会话内执行受限的本服任务和战斗操作。只输出固定字段的事件摘要。
using EventSink = std::function<void(const nlohmann::json&)>;
[[nodiscard]] nlohmann::json play(std::string_view edition, std::string_view region,
                                  std::string_view host, int dispatch_port, int game_port,
                                  std::string_view username, std::string_view password,
                                  bool local_kcp, std::istream& input, const EventSink& emit,
                                  const Tls& tls = {});

} // namespace io::xiaohua::client
