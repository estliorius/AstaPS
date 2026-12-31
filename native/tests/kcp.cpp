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
    expect<std::invalid_argument>([] { (void)exchange_many(1, {}); });
    expect<std::invalid_argument>([&] { (void)exchange_many(1, std::vector<Request>(33, request)); });
    expect<std::invalid_argument>([&] { (void)exchange_many(1, {request, {token, -1, binary}}); });
    expect<std::invalid_argument>([&] { (void)exchange_many(1, {request}, 10001ms); });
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

    void push(char id, std::string_view payload, char fragment = 0, char sequence = 0, char una = 0) {
        std::string segment(24, '\0');
        segment[0] = id;
        segment[4] = 81;
        segment[5] = fragment;
        segment[6] = 64;
        segment[12] = sequence;
        segment[16] = una;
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
    Peer(port).push(1, "XK02" + wire.substr(4));
    Peer(port).push(2, wire.substr(0, wire.size() - 1));
    Peer(port).push(3, wire + "trailing");
    Peer(port).push(4, wire.substr(0, 18) + std::string(64, '?') + "z");
    Peer(port).push(5, wire.substr(0, 6) + std::string(1, '\x80') + wire.substr(7));
    peer.push(6, wire, 127);
    peer.push(7, wire);
    peer.push(7, wire);
    const Request ok{token, 0, "z"};
    require(exchange(port, ok).body == "ok");
    require(calls == 2);

    // A single peer abandoning many partial requests cannot fill the listener.
    for (char i = 10; i < 50; ++i) peer.push(i, wire, 1);
    require(exchange(port, ok, 1s).status == 200);
    require(calls == 3 && server.running());
    std::this_thread::sleep_for(2200ms);
    peer.push(55, wire);
    require(exchange(port, ok).status == 200);
    require(calls == 5);
}

void streaming() {
    std::atomic<int> calls = 0;
    bool revoked = false;
    LocalServer server(0, [&](const Request& q) -> Response {
        ++calls;
        if (revoked || q.token != token) return {401, {}, "UNAUTHORIZED"};
        if (q.frame == "conflict") return {409, 19, "CONFLICT"};
        if (q.frame == "logout") revoked = true;
        return {200, q.revision, q.frame};
    });
    const auto port = server.start();
    const Request ok{token, {}, binary};
    expect<std::invalid_argument>([&] { (void)exchange_many(port, {ok, {std::string(64, 'b'), {}, binary}}); });
    require(calls == 0);
    std::vector<Request> requests;
    for (std::size_t size : {65536U - 84, 65536U - 20, 65536U, static_cast<unsigned>(max_frame)})
        requests.push_back({token, size, std::string(size, '\0')});
    for (int i = 4; i < 32; ++i) requests.push_back({token, i, binary});
    const auto replies = exchange_many(port, requests);
    require(replies.size() == requests.size() && calls == 32);
    for (std::size_t i = 0; i < requests.size(); ++i) {
        require(replies[i].status == 200 && replies[i].revision == requests[i].revision);
        require(replies[i].body == requests[i].frame);
    }
    auto result = exchange_many(port, {ok, {token, 0, "conflict"}, ok});
    require(result.size() == 2 && result.back().status == 409 && result.back().revision == 19 && calls == 34);
    result = exchange_many(port, {{token, {}, "logout"}, ok, ok});
    require(result.size() == 2 && result.front().status == 200 && result.back().status == 401 && calls == 36);
    // End-of-stream ACKs must promptly release the conversation, including errors.
    for (int i = 0; i < 40; ++i) require(exchange_many(port, {ok, ok}).front().status == 401);
}

void turn_order() {
    std::atomic<int> calls = 0;
    LocalServer server(0, [&](const Request& q) -> Response {
        if (q.frame == "barrier") return {200, {}, "ready"};
        ++calls;
        return {200, {}, "ok"};
    });
    const auto port = server.start();
    const auto check = [&](int expected) {
        require(exchange(port, {token, {}, "barrier"}).status == 200);
        require(calls == expected);
    };
    const auto wire = [](char index, char total, const std::string& credential) {
        return "XK02" + std::string(13, '\0') + '\x01' + index + total + credential + "z";
    };
    Peer peer(port), other(port);
    const auto first = wire(1, 2, token), second = wire(2, 2, token);
    peer.push(1, first);
    peer.push(1, first); // KCP retransmission
    other.push(1, second); // no turn may migrate to another source port
    check(1);
    peer.push(1, second, 0, 1, 1);
    peer.push(1, second, 0, 1, 1);
    peer.push(1, wire(3, 3, token), 0, 2, 2);
    peer.push(1, first); // delayed first segment after the final ACK
    check(2);

    peer.push(2, first);
    peer.push(2, first, 0, 1, 1); // repeated application turn at a fresh KCP sequence
    peer.push(3, first);
    peer.push(3, wire(2, 3, token), 0, 1, 1); // changing the negotiated total
    peer.push(4, first);
    peer.push(4, wire(2, 2, std::string(64, 'b')), 0, 1, 1);
    check(5);
    other.push(5, first);
    other.push(5, second, 0, 1, 0); // pipelined without acknowledging the reply
    other.push(6, wire(1, 33, token));
    other.push(7, wire(0, 2, token));
    check(6);
}

void total_deadline() {
    std::atomic<int> calls = 0;
    LocalServer server(0, [&](const Request& q) -> Response {
        ++calls;
        std::this_thread::sleep_for(75ms);
        return {200, q.revision, q.frame};
    });
    const auto port = server.start();
    const Request ok{token, {}, binary};
    expect<std::runtime_error>([&] { (void)exchange_many(port, {ok, ok, ok}, 120ms); });
    server.stop();
    require(calls > 0 && calls <= 2);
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
    streaming();
    turn_order();
    total_deadline();
    invalid_and_idle();
    shutdown();
}
