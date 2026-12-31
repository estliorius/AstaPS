#include <io/xiaohua/transport/listener.hpp>

#include <atomic>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <type_traits>
#include <charconv>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace io::xiaohua::transport {
namespace {
using namespace std::chrono_literals;

class Connections final : public httplib::TaskQueue {
public:
    explicit Connections(runtime::WorkPool& workers) : workers_(workers) {}
    bool enqueue(runtime::Action task) override { return workers_.submit(std::move(task)); }
    void shutdown() override { workers_.shutdown(); }
private:
    runtime::WorkPool& workers_;
};

bool configure_tls(SSL_CTX& context, const Endpoint& endpoint) {
    if (endpoint.certificate.empty() || endpoint.private_key.empty()) return false;
    // A service must never block on a terminal prompt for an encrypted PEM file.
    SSL_CTX_set_default_passwd_cb(&context, [](char*, int, int, void*) -> int { return 0; });
    // OpenSSL's Windows file API accepts UTF-8 names, unlike path::string()
    // which converts via the active ANSI code page and may lose characters.
    const auto certificate = endpoint.certificate.u8string();
    const auto key = endpoint.private_key.u8string();
    if (!SSL_CTX_set_min_proto_version(&context, TLS1_2_VERSION) ||
        !SSL_CTX_use_certificate_chain_file(&context, reinterpret_cast<const char*>(certificate.c_str())) ||
        !SSL_CTX_use_PrivateKey_file(&context, reinterpret_cast<const char*>(key.c_str()), SSL_FILETYPE_PEM) ||
        !SSL_CTX_check_private_key(&context)) return false;
    auto* leaf = SSL_CTX_get0_certificate(&context);
    return leaf && X509_cmp_current_time(X509_get0_notBefore(leaf)) < 0 &&
           X509_cmp_current_time(X509_get0_notAfter(leaf)) > 0;
}

std::unique_ptr<httplib::Server> make_server(const Endpoint& endpoint) {
    if (endpoint.port < 0 || endpoint.port > 65535 || endpoint.address.empty() ||
        endpoint.address.find('\0') != std::string::npos) {
        throw std::invalid_argument("invalid listener endpoint");
    }
    if (endpoint.certificate.empty() && endpoint.private_key.empty()) return std::make_unique<httplib::Server>();
    // cpp-httplib 0.18 passes SSL_CTX&, newer releases use an opaque
    // pointer for the selected TLS provider. We always link the OpenSSL backend.
    auto tls = std::make_unique<httplib::SSLServer>([&endpoint](auto&& context) {
        if constexpr (std::is_pointer_v<std::remove_reference_t<decltype(context)>>) {
            return context && configure_tls(*static_cast<SSL_CTX*>(context), endpoint);
        } else {
            return configure_tls(context, endpoint);
        }
    });
    if (!tls->is_valid()) throw std::runtime_error("cannot initialize TLS");
    return tls;
}

void reply(httplib::Response& response, int status, const char* code) {
    response.status = status;
    response.set_content(std::string("{\"retcode\":-1,\"error\":\"") + code + "\"}", "application/json");
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}

bool local_host(std::string_view name) {
    for (std::string_view accepted : {"127.0.0.1", "localhost", "[::1]", "[0:0:0:0:0:0:0:1]"}) {
        if (!name.starts_with(accepted)) continue;
        auto suffix = name.substr(accepted.size());
        if (suffix.empty()) return true;
        if (suffix.size() < 2 || suffix.front() != ':') return false;
        int port = 0;
        const auto end = suffix.data() + suffix.size();
        const auto result = std::from_chars(suffix.data() + 1, end, port);
        return result.ec == std::errc{} && result.ptr == end && port > 0 && port <= 65535;
    }
    return false;
}
} // namespace

bool valid_tls(const Endpoint& endpoint) {
    if (endpoint.certificate.empty() && endpoint.private_key.empty()) return true;
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> check(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
    const bool valid = check && configure_tls(*check, endpoint);
    ERR_clear_error();
    return valid;
}

struct Listener::Impl {
    const Endpoint endpoint;
    std::unique_ptr<httplib::Server> server;
    runtime::WorkPool workers;
    std::atomic<bool> exited{false};
    std::thread thread;

    Impl(Endpoint params, httplib::Server::Handler handler)
        : endpoint(std::move(params)), server(make_server(endpoint)), workers(endpoint.workers, endpoint.queue_size) {
        server->new_task_queue = [this] { return new Connections(workers); };
        server->set_socket_options([](socket_t socket) {
            const int enabled = 1;
#ifdef _WIN32
            setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&enabled), sizeof enabled);
#else
            // Do not use SO_REUSEPORT. A second server must report a bind failure.
            setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof enabled);
#endif
        });
        server->set_tcp_nodelay(true);
        server->set_payload_max_length((1U << 20) + 4108);
        server->set_read_timeout(3);
        server->set_write_timeout(3);
        server->set_keep_alive_timeout(1);
        server->set_keep_alive_max_count(8);
        server->set_default_headers({{"Cache-Control", "no-store"},
                                     {"X-Content-Type-Options", "nosniff"},
                                     {"Referrer-Policy", "no-referrer"},
                                     {"Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'"}});
        server->set_pre_routing_handler([](const auto& request, auto& response) {
            // Bound memory in the uncompressed representation. No form, multipart
            // or compressed bodies are accepted on the native API.
            if (request.has_header("Content-Encoding") || request.has_header("Transfer-Encoding") ||
                request.get_header_value_count("Content-Length") > 1 ||
                request.get_header_value_count("Host") > 1 || request.get_header_value_count("Authorization") > 1) {
                response.set_header("Connection", "close");
                reply(response, 400, "INVALID_HEADERS");
                return httplib::Server::HandlerResponse::Handled;
            }
            if (request.method == "POST") {
                auto type = lower(request.get_header_value("Content-Type"));
                type.resize(std::min(type.size(), type.find(';')));
                if (request.get_header_value_count("Content-Type") != 1 ||
                    (type != "application/json" && type != "application/octet-stream" && type != "application/x-protobuf")) {
                    response.set_header("Connection", "close");
                    reply(response, 415, "UNSUPPORTED_CONTENT_TYPE");
                    return httplib::Server::HandlerResponse::Handled;
                }
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });
        server->set_exception_handler([](const auto&, auto& response, auto) { reply(response, 500, "INTERNAL_ERROR"); });
        server->set_error_handler([](const auto&, auto& response) {
            if (response.body.empty()) reply(response, response.status, "HTTP_ERROR");
        });
        server->Get(R"(/.*)", handler);
        server->Post(R"(/.*)", handler);
        server->Delete(R"(/.*)", std::move(handler));
    }
};

Listener::Listener(Endpoint endpoint, httplib::Server::Handler handler)
    : impl_(std::make_unique<Impl>(std::move(endpoint), std::move(handler))) {}
Listener::~Listener() { stop(); }

int Listener::start() {
    auto& i = *impl_;
    if (i.thread.joinable() || i.exited) throw std::logic_error("listener is single use");
    const auto& host = i.endpoint.address;
    int port = i.endpoint.port;
    if (port == 0) port = i.server->bind_to_any_port(host);
    else if (!i.server->bind_to_port(host, port)) port = -1;
    if (port < 1) throw std::runtime_error("listener bind failed");
    i.thread = std::thread([&i] {
        try {
            i.server->listen_after_bind();
        } catch (...) {
            // The control loop observes exited and tears down all other listeners.
        }
        i.exited = true;
    });
    const auto deadline = runtime::Clock::now() + 5s;
    while (!running() && !i.exited && runtime::Clock::now() < deadline) std::this_thread::sleep_for(1ms);
    if (!running()) {
        stop();
        throw std::runtime_error("listener failed to start");
    }
    return port;
}

bool Listener::running() const { return !impl_->exited && impl_->server->is_running(); }
runtime::PoolSnapshot Listener::snapshot() const { return impl_->workers.snapshot(); }

void Listener::stop() {
    auto& i = *impl_;
    if (i.thread.joinable()) {
        i.server->stop();
        i.thread.join();
    }
    i.workers.shutdown();
    i.exited = true;
}

bool local_metrics_request(const httplib::Request& request) {
    if (request.remote_addr != "127.0.0.1" && request.remote_addr != "::1" &&
        request.remote_addr != "::ffff:127.0.0.1") return false;
    if (request.get_header_value_count("Host") != 1 || !local_host(lower(request.get_header_value("Host")))) {
        return false;
    }
    for (const auto& [raw, value] : request.headers) {
        auto key = lower(raw);
        if (key == "origin" || key == "forwarded" || key == "via" || key == "x-real-ip" ||
            key == "cf-connecting-ip" || key.starts_with("x-forwarded-") || key.starts_with("sec-fetch-")) {
            return false;
        }
    }
    return true;
}
} // namespace io::xiaohua::transport
