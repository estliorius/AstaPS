#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace io::xiaohua::kcp {

struct Request {
    std::string token;
    std::optional<std::int64_t> revision;
    std::string frame;
};

struct Response {
    int status;
    std::optional<std::int64_t> revision;
    std::string body;
};

// Single-use IPv4 loopback listener. The handler runs on the I/O thread and
// must authenticate every request. stop() waits for an active handler to return.
class LocalServer {
public:
    LocalServer(int port, std::function<Response(const Request&)> handler);
    ~LocalServer();

    int start(); // Returns the bound port, including when port 0 was requested.
    void stop();
    [[nodiscard]] bool running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A fresh conversation per request. A timeout does not imply the request failed.
[[nodiscard]] Response exchange(int port, const Request& request,
                                std::chrono::milliseconds timeout = std::chrono::seconds(3));

// One XK02 conversation, one token, 1..32 requests in order. A non-200
// response ends the conversation and is included in the returned prefix.
// A timeout covers all turns. Already dispatched writes are not rolled back.
[[nodiscard]] std::vector<Response> exchange_many(int port, const std::vector<Request>& requests,
                                                 std::chrono::milliseconds timeout = std::chrono::seconds(10));

} // namespace io::xiaohua::kcp
