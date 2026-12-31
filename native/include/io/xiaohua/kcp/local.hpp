#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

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

} // namespace io::xiaohua::kcp
