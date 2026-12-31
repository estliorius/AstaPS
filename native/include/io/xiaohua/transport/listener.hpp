#pragma once

#include <io/xiaohua/runtime/runtime.hpp>
#include <httplib.h>
#include <filesystem>
#include <memory>
#include <string>

namespace io::xiaohua::transport {

struct Endpoint {
    std::string address;
    int port;
    unsigned workers = 4;
    unsigned queue_size = 64;
    std::filesystem::path certificate;
    std::filesystem::path private_key;
};

// Load the same TLS policy as a live listener without binding a port,
// opening storage, asking for a passphrase, or starting worker threads.
bool valid_tls(const Endpoint& endpoint);

// Owns the listener, its bounded worker queue and all in-flight handlers.
// start returns only when the port has been bound and the accept loop is live.
class Listener {
public:
    Listener(Endpoint endpoint, httplib::Server::Handler handler);
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    int start();
    void stop();
    bool running() const;
    runtime::PoolSnapshot snapshot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool local_metrics_request(const httplib::Request& request);
} // namespace io::xiaohua::transport
