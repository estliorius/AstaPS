#include <io/xiaohua/transport/listener.hpp>
#include <future>
#include <stdexcept>
#include <vector>

using namespace io::xiaohua::transport;
namespace {
void require(bool condition) {
    if (!condition) throw std::runtime_error("transport check failed");
}
} // namespace

int main() {
    httplib::Request example;
    example.set_header("Host", "[::1]:8088");
    example.remote_addr = "::1";
    require(local_metrics_request(example));
    example.remote_addr = "192.0.2.1";
    require(!local_metrics_request(example));
    example.remote_addr = "127.0.0.1";
    for (const auto& host : {"localhost.example", "127.0.0.1:bogus", "[::1]:65536", "127.0.0.1:80/x", ""}) {
        auto r = example;
        r.headers.clear();
        r.set_header("Host", host);
        require(!local_metrics_request(r));
    }
    for (const auto& header : {"Origin", "Forwarded", "X-FORWARDED-for", "X-Real-IP", "CF-Connecting-IP",
                               "Via", "Sec-Fetch-Dest", "Host"}) {
        auto r = example;
        r.set_header(header, "localhost");
        require(!local_metrics_request(r));
    }
    auto handler = [](const httplib::Request& request, httplib::Response& response) {
        if (request.path == "/throw") throw std::runtime_error("never echo this");
        response.status = local_metrics_request(request) ? 200 : 403;
        response.set_content(request.method == "GET" ? "live" : request.body, "text/plain");
    };
    Endpoint endpoint{"127.0.0.1", 0, 4, 16, {}, {}};
    Listener server(endpoint, handler);
    endpoint.port = server.start();
    require(server.running());
    try {
        Listener second(endpoint, handler);
        second.start();
        throw std::logic_error("duplicate bind allowed");
    } catch (const std::runtime_error&) {}
    auto exercise = [port = endpoint.port] {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(2);
        client.set_read_timeout(3);
        auto health = client.Get("/");
        require(health && health->status == 200 && health->body == "live");
        require(health->get_header_value("Cache-Control") == "no-store");
        auto proxy = client.Get("/", httplib::Headers{{"X-Forwarded-For", "127.0.0.1"}});
        require(proxy && proxy->status == 403);
        auto error = client.Get("/throw");
        require(error && error->status == 500 && error->body.find("never echo") == std::string::npos);
        auto unsupported = client.Post("/", "body", "text/plain");
        require(unsupported && unsupported->status == 415);
        auto ok = client.Post("/", "{}", "application/json; charset=utf-8");
        require(ok && ok->status == 200 && ok->body == "{}");
    };
    std::vector<std::future<void>> sessions;
    for (int i = 0; i < 8; ++i) sessions.emplace_back(std::async(std::launch::async, exercise));
    for (auto& session : sessions) session.get();
    server.stop();
    server.stop();
    require(!server.running() && !server.snapshot().accepting && server.snapshot().completed >= 8);
    Listener again(endpoint, handler);
    require(again.start() == endpoint.port);
    exercise();
}
