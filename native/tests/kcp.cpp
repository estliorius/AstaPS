#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <unistd.h>
#endif

#include <io/xiaohua/kcp/local.hpp>

#include <atomic>
#include <future>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

using namespace io::xiaohua::kcp;
using namespace std::chrono_literals;

namespace {
constexpr std::size_t max_frame = (1U << 20) + 4108;
const std::string token(64, 'a');
const std::string binary("ping\0\xff", 6);

void require(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) throw std::runtime_error("KCP test failed at line " + std::to_string(where.line()));
}

template<class Error, class F>
void expect(F action, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    require(false, where);
}

void arguments() {
    const auto echo = [](const Request& q) -> Response { return {200, q.revision, q.frame}; };
    expect<std::invalid_argument>([&] { LocalServer bad(-1, echo); });
    expect<std::invalid_argument>([&] { LocalServer bad(65536, echo); });
    expect<std::invalid_argument>([] { LocalServer bad(0, {}); });
    const Request request{token, {}, binary};
    for (int port : {-1, 0, 65536})
        expect<std::invalid_argument>([&] { (void)exchange(port, request); });
    for (auto ms : {-1ms, 0ms, 10001ms})
        expect<std::invalid_argument>([&] { (void)exchange(1, request, ms); });
    for (auto bad : {std::string(), token.substr(1), token + "a", std::string(64, 'g'), std::string(64, '\0')})
        expect<std::invalid_argument>([&] { (void)exchange(1, {bad, {}, binary}); });
    expect<std::invalid_argument>([] { (void)exchange(1, {token, -1, binary}); });
    expect<std::invalid_argument>([] { (void)exchange(1, {token, {}, {}}); });
    expect<std::invalid_argument>([] { (void)exchange(1, {token, {}, std::string(max_frame + 1, 'x')}); });
}

void fragmented(int port, int index) {
    std::string frame(70000 + 1001 * index, static_cast<char>(index));
    frame.replace(65534, binary.size(), binary);
    const auto response = exchange(port, {token, index, frame}, 5s);
    require(response.status == 200 && response.body == frame && response.revision == index);
}

void round_trip() {
    std::atomic<bool> revoked = false;
    const auto handle = [&](const Request& q) -> Response {
        if (q.token != token || revoked) return {401, {}, "UNAUTHORIZED"};
        if (q.frame == "throw") throw std::runtime_error(q.token);
        if (q.frame == "leak") return {400, {}, q.token};
        if (q.frame == "size") return {200, {}, std::string(max_frame + 1, 'x')};
        if (q.frame == "conflict") return {409, 17, "CONFLICT"};
        return {200, q.revision, q.frame};
    };
    LocalServer server(0, handle);
    require(!server.running());
    const int port = server.start();
    require(port > 0 && server.running());
    expect<std::logic_error>([&] { server.start(); });
    LocalServer duplicate(port, handle);
    expect<std::runtime_error>([&] { duplicate.start(); });
    require(!duplicate.running());

    const Request request{token, {}, binary};
    auto response = exchange(port, request);
    require(response.status == 200 && response.body == binary && !response.revision);
    revoked = true;
    response = exchange(port, request);
    require(response.status == 401 && response.body == "UNAUTHORIZED");
    revoked = false;
    require(exchange(port, {std::string(64, 'A'), 0, binary}).status == 401);
    response = exchange(port, {token, 0, "conflict"});
    require(response.status == 409 && response.revision == 17 && response.body == "CONFLICT");
    for (auto trigger : {"throw", "leak", "size"}) {
        response = exchange(port, {token, {}, trigger});
        require(response.status == 500 && response.body == "INTERNAL_ERROR" && !response.revision);
    }
    const auto max_revision = std::numeric_limits<std::int64_t>::max();
    for (std::size_t size : {65536U - 82, 65536U - 18, 65536U, static_cast<unsigned>(max_frame)}) {
        const std::string frame(size, '\0');
        response = exchange(port, {token, max_revision, frame}, 5s);
        require(response.status == 200 && response.revision == max_revision && response.body == frame);
    }

    // More requests than the server's active conversation limit, then concurrent peers.
    for (int i = 0; i < 40; ++i) fragmented(port, i);
    std::vector<std::future<void>> clients;
    for (int i = 0; i < 6; ++i) clients.emplace_back(std::async(std::launch::async, fragmented, port, i));
    for (auto& client : clients) client.get();

    server.stop();
    server.stop();
    require(!server.running());
    expect<std::logic_error>([&] { server.start(); });
    expect<std::runtime_error>([&] { (void)exchange(port, request, 50ms); });
    {
        LocalServer rebound(port, handle);
        require(rebound.start() == port);
        require(exchange(port, request).status == 200);
    }
    LocalServer after_destructor(port, handle);
    require(after_destructor.start() == port);
}

sockaddr_in loopback(int port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    return address;
}

// Independent fixture for malformed UDP packets and one-segment KCP messages.
class Peer {
public:
    explicit Peer(int port) : server_(loopback(port)) {
        auto local = loopback(0);
        require(bind(fd_, reinterpret_cast<const sockaddr*>(&local), sizeof local) == 0);
    }
    ~Peer() {
#ifdef _WIN32
        closesocket(fd_);
#else
        close(fd_);
#endif
    }

    void send(std::string_view bytes) {
        const int n = static_cast<int>(bytes.size());
        require(sendto(fd_, bytes.data(), n, 0, reinterpret_cast<const sockaddr*>(&server_), sizeof server_) == n);
    }

    void push(char id, std::string_view payload, char fragment = 0) {
        std::string segment(24, '\0');
        segment[0] = id;
        segment[4] = 81;
        segment[5] = fragment;
        segment[6] = 64;
        require(payload.size() <= 255);
        segment[20] = static_cast<char>(payload.size());
        segment += payload;
        send(segment);
    }

private:
#ifdef _WIN32
    SOCKET fd_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#else
    int fd_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    sockaddr_in server_;
};

void invalid_and_idle() {
    std::atomic<int> calls = 0;
    LocalServer server(0, [&](const Request& q) -> Response {
        ++calls;
        if (q.token != token || q.frame != "z" || q.revision != 0) return {400, {}, "BAD_REQUEST"};
        return {200, 0, "ok"};
    });
    const auto port = server.start();
    Peer peer(port);
    const auto wire = "XK01" + std::string(13, '\0') + '\x01' + token + "z";
    peer.send("noise");
    peer.send(std::string(1201, 'x'));
    peer.push(0, wire);
    peer.push(1, "XK02" + wire.substr(4));
    peer.push(2, wire.substr(0, wire.size() - 1));
    peer.push(3, wire + "trailing");
    peer.push(4, wire.substr(0, 18) + std::string(64, '?') + "z");
    peer.push(5, wire.substr(0, 6) + std::string(1, '\x80') + wire.substr(7));
    peer.push(6, wire, 127);
    peer.push(7, wire);
    peer.push(7, wire);
    const Request ok{token, 0, "z"};
    require(exchange(port, ok).body == "ok");
    require(calls == 2);

    // Abandoned partial KCP messages fill the remaining slots. Idle collection
    // must restore capacity before the 10-second hard lifetime elapses.
    for (char i = 10; i < 50; ++i) peer.push(i, "unfinished", 1);
    const auto start = std::chrono::steady_clock::now();
    expect<std::runtime_error>([&] { (void)exchange(port, ok, 80ms); });
    require(std::chrono::steady_clock::now() - start < 1s);
    require(exchange(port, ok, 5s).status == 200);
    require(calls == 3 && server.running());
}

void shutdown() {
    std::promise<void> entered;
    std::atomic<bool> saw_stop = false;
    LocalServer server(0, [&](const Request&) -> Response {
        entered.set_value();
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (server.running() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
        saw_stop = !server.running();
        return {200, {}, "done"};
    });
    const auto port = server.start();
    expect<std::runtime_error>([&] { (void)exchange(port, {token, {}, binary}, 50ms); });
    require(entered.get_future().wait_for(2s) == std::future_status::ready);
    server.stop();
    require(saw_stop && !server.running());
}
} // namespace

int main() {
    arguments();
    round_trip();
    invalid_and_idle();
    shutdown();
}
