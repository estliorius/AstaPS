#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

#include <io/xiaohua/kcp/local.hpp>
#include <ikcp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace io::xiaohua::kcp {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Handler = std::function<Response(const Request&)>;
using Revision = std::optional<std::int64_t>;

constexpr int mtu = 1200;
constexpr int segment_header = 24;
constexpr unsigned char push = 81, ack = 82, window_tell = 84;
constexpr std::size_t max_frame = (1U << 20) + 4108;
constexpr std::size_t chunk = 64 * 1024; // fits the message-mode KCP receive window
constexpr std::size_t max_sessions = 32;
constexpr auto lifetime = 10s;
constexpr auto idle_limit = 2s;
constexpr auto tick = 10ms;
constexpr std::string_view magic = "XK01";
constexpr std::size_t header = 18;
constexpr std::size_t token_size = 64;
constexpr auto absent = std::numeric_limits<std::uint64_t>::max();

bool valid_token(std::string_view token) {
    return token.size() == token_size && token.find_first_not_of("0123456789abcdefABCDEF") == token.npos;
}

bool valid_response(const Response& response) {
    if (response.revision && *response.revision < 0) return false;
    if (response.body.empty()) return false;
    if (response.status == 200) return response.body.size() <= max_frame;
    return response.status >= 400 && response.status <= 599 && response.body.size() <= 63 &&
           response.body.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos;
}

void put(std::string& out, std::uint64_t value, int bytes) {
    while (bytes > 0) out.push_back(static_cast<char>((value >> (8 * --bytes)) & 255));
}

std::uint64_t get(std::string_view wire, std::size_t offset, int bytes) {
    std::uint64_t value = 0;
    while (bytes-- > 0) value = (value << 8) | static_cast<unsigned char>(wire[offset++]);
    return value;
}

// Status zero distinguishes requests. No token is ever part of the response.
std::string encode(int status, Revision revision, std::string_view token, std::string_view body) {
    std::string wire(magic);
    wire.reserve(header + token.size() + body.size());
    put(wire, status, 2);
    put(wire, revision ? static_cast<std::uint64_t>(*revision) : absent, 8);
    put(wire, body.size(), 4);
    wire += token;
    wire += body;
    return wire;
}

struct InvalidEnvelope {};

Revision revision_of(std::string_view wire) {
    const auto value = get(wire, 6, 8);
    if (value == absent) return std::nullopt;
    if (value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) throw InvalidEnvelope{};
    return static_cast<std::int64_t>(value);
}

std::size_t expected_size(std::string_view wire, bool request) {
    if (wire.size() < header || !wire.starts_with(magic)) throw InvalidEnvelope{};
    const auto status = get(wire, 4, 2);
    const auto length = get(wire, 14, 4);
    if (!length || length > max_frame) throw InvalidEnvelope{};
    if (request) {
        if (status || !valid_token(wire.substr(header, token_size))) throw InvalidEnvelope{};
    } else if (status != 200 && (status < 400 || status > 599 || length > 63)) {
        throw InvalidEnvelope{};
    }
    return header + (request ? token_size : 0) + static_cast<std::size_t>(length);
}

Response dispatch(const Handler& handler, std::string wire) {
    auto revision = revision_of(wire);
    auto token = wire.substr(header, token_size);
    wire.erase(0, header + token_size);
    try {
        auto response = handler({std::move(token), revision, std::move(wire)});
        if (valid_response(response)) return response;
    } catch (...) {
        // Handler exceptions may contain credentials or application data.
    }
    return {500, {}, "INTERNAL_ERROR"};
}

sockaddr_in loopback(int port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    return address;
}

#ifdef _WIN32
using Handle = SOCKET;
using AddressLength = int;
constexpr auto invalid = INVALID_SOCKET;
#else
using Handle = int;
using AddressLength = socklen_t;
constexpr auto invalid = -1;
#endif

class Udp {
public:
    Udp() {
#ifdef _WIN32
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("cannot initialize Winsock");
#endif
    }
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    ~Udp() {
#ifdef _WIN32
        if (fd_ != invalid) closesocket(fd_);
        WSACleanup();
#else
        if (fd_ != invalid) close(fd_);
#endif
    }

    int open(int port) {
        fd_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd_ == invalid) throw std::runtime_error("cannot create local UDP socket");
#ifdef _WIN32
        const int enabled = 1;
        u_long mode = 1;
        if (setsockopt(fd_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&enabled), sizeof enabled)
            || ioctlsocket(fd_, FIONBIO, &mode)) {
#else
        if (fcntl(fd_, F_SETFD, FD_CLOEXEC) == -1 || fcntl(fd_, F_SETFL, O_NONBLOCK) == -1) {
#endif
            throw std::runtime_error("cannot configure local UDP socket");
        }
        auto address = loopback(port);
        AddressLength size = sizeof address;
        if (bind(fd_, reinterpret_cast<const sockaddr*>(&address), size) ||
            getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &size)) {
            throw std::runtime_error("cannot bind local UDP socket");
        }
        return ntohs(address.sin_port);
    }

    void send(const sockaddr_in& peer, const char* bytes, int length) const noexcept {
        // KCP retransmits dropped datagrams, including transient send buffer exhaustion.
        sendto(fd_, bytes, length, 0, reinterpret_cast<const sockaddr*>(&peer), sizeof peer);
    }

    std::string_view receive(sockaddr_in& peer, std::chrono::milliseconds wait) {
        const int ms = static_cast<int>(wait.count());
#ifdef _WIN32
        WSAPOLLFD item{fd_, POLLRDNORM, 0};
        const int ready = WSAPoll(&item, 1, ms);
        if (ready < 0 && WSAGetLastError() == WSAEINTR) return {};
#else
        pollfd item{fd_, POLLIN, 0};
        const int ready = poll(&item, 1, ms);
        if (ready < 0 && errno == EINTR) return {};
#endif
        if (ready < 0) throw std::runtime_error("local UDP poll failed");
        if (!ready) return {};
        AddressLength size = sizeof peer;
        const auto n = recvfrom(fd_, buffer_.data(), mtu + 1, 0, reinterpret_cast<sockaddr*>(&peer), &size);
        if (n < 0) {
#ifdef _WIN32
            const int error = WSAGetLastError();
            if (error == WSAEMSGSIZE || error == WSAECONNRESET || error == WSAEWOULDBLOCK || error == WSAEINTR)
                return {};
#else
            if (errno == EINTR || errno == EWOULDBLOCK || errno == EAGAIN || errno == ECONNREFUSED) return {};
#endif
            throw std::runtime_error("local UDP receive failed");
        }
        if (n < segment_header || n > mtu || size != sizeof peer || peer.sin_family != AF_INET ||
            peer.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || !peer.sin_port) return {};
        return {buffer_.data(), static_cast<std::size_t>(n)};
    }

private:
    Handle fd_ = invalid;
    std::array<char, mtu + 1> buffer_{};
};

IUINT32 millis(Clock::time_point now) {
    return static_cast<IUINT32>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
}

// Inspect the entire datagram before handing any of its segments to KCP.
// ikcp_getconv decodes a little-endian 32-bit word, including unaligned words.
bool valid_datagram(std::string_view packet, IUINT32 conv, IUINT32 now) {
    constexpr auto max_fragments = (chunk + (mtu - segment_header) - 1) / (mtu - segment_header);
    while (!packet.empty()) {
        if (packet.size() < segment_header || ikcp_getconv(packet.data()) != conv) return false;
        const auto command = static_cast<unsigned char>(packet[4]);
        const auto fragment = static_cast<unsigned char>(packet[5]);
        const auto length = ikcp_getconv(packet.data() + 20);
        if (length > packet.size() - segment_header) return false;
        if (command == push) {
            if (!length || fragment >= max_fragments) return false;
        } else {
            if (command < ack || command > window_tell || length || fragment) return false;
            // ACK timestamps echo our clock. Keep invalid RTT samples out of KCP.
            if (command == ack && now - ikcp_getconv(packet.data() + 8) > 60000U) return false;
        }
        packet.remove_prefix(segment_header + length);
    }
    return conv != 0;
}

class Channel {
public:
    Channel(const Udp& socket, sockaddr_in peer, IUINT32 conv, Clock::time_point now)
        : socket_(socket), peer_(peer), kcp_(ikcp_create(conv, this), ikcp_release),
          expires_(now + lifetime), idle_(now + idle_limit) {
        if (!kcp_ || ikcp_setmtu(kcp_.get(), mtu) < 0) throw std::runtime_error("cannot initialize KCP");
        ikcp_setoutput(kcp_.get(), [](const char* data, int size, ikcpcb*, void* user) {
            auto& self = *static_cast<Channel*>(user);
            self.socket_.send(self.peer_, data, size);
            return 0;
        });
        ikcp_nodelay(kcp_.get(), 1, static_cast<int>(tick.count()), 2, 1);
        update(now);
    }
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    void update(Clock::time_point now) { ikcp_update(kcp_.get(), millis(now)); }
    bool done() const { return replied_ && ikcp_waitsnd(kcp_.get()) == 0; }
    bool expired(Clock::time_point now) const { return expires_ <= now || idle_ <= now; }

    void reply(const Response& response) {
        replied_ = true;
        // Discard partial input on a framing error as well as on a successful request.
        std::string{}.swap(wire_);
        send(encode(response.status, response.revision, {}, response.body));
    }

    void send(std::string_view wire) {
        while (!wire.empty()) {
            const int size = static_cast<int>(std::min(chunk, wire.size()));
            if (ikcp_send(kcp_.get(), wire.data(), size) != size) throw std::runtime_error("KCP queue failed");
            wire.remove_prefix(size);
        }
        ikcp_flush(kcp_.get());
    }

    std::optional<std::string> input(std::string_view packet, bool request, Clock::time_point now) {
        idle_ = now + idle_limit;
        update(now);
        auto* kcp = kcp_.get();
        if (ikcp_input(kcp, packet.data(), static_cast<long>(packet.size())) < 0) return {};
        // Bound the ACK list even if the peer sends duplicates faster than the update interval.
        if (kcp->ackcount >= 16 || ikcp_waitsnd(kcp) > 0) ikcp_flush(kcp);
        if (replied_) return {};
        for (int size; (size = ikcp_peeksize(kcp)) >= 0;) {
            if (!size || static_cast<std::size_t>(size) > chunk) throw InvalidEnvelope{};
            const auto offset = wire_.size();
            wire_.resize(offset + size);
            if (ikcp_recv(kcp, wire_.data() + offset, size) != size) throw InvalidEnvelope{};
            auto total = expected_size(wire_, request);
            if (wire_.size() > total) throw InvalidEnvelope{};
            if (wire_.size() == total) {
                ikcp_flush(kcp);
                return std::move(wire_);
            }
            if (static_cast<std::size_t>(size) != chunk) throw InvalidEnvelope{};
        }
        return {};
    }

private:
    const Udp& socket_;
    const sockaddr_in peer_;
    std::unique_ptr<ikcpcb, decltype(&ikcp_release)> kcp_;
    const Clock::time_point expires_;
    Clock::time_point idle_;
    bool replied_ = false;
    std::string wire_;
};

} // namespace

struct LocalServer::Impl {
    const int port;
    const Handler handler;
    std::mutex lifecycle;
    std::atomic<bool> active = false;
    bool started = false;
    std::thread worker;

    Impl(int number, Handler callback) : port(number), handler(std::move(callback)) {
        if (port < 0 || port > 65535 || !handler) throw std::invalid_argument("invalid local KCP server");
    }

    void listen(Udp& socket) {
        using Key = std::pair<std::uint16_t, IUINT32>;
        std::map<Key, Channel> sessions;
        // Remember only endpoint IDs briefly so a late PUSH cannot repeat a completed operation.
        std::deque<std::pair<Key, Clock::time_point>> recent;
        auto retire = [&](auto it, Clock::time_point now) {
            if (recent.size() == 1024) recent.pop_front();
            recent.emplace_back(it->first, now + lifetime);
            return sessions.erase(it);
        };
        auto next_tick = Clock::now();
        while (active) {
            sockaddr_in peer{};
            auto packet = socket.receive(peer, tick);
            const auto now = Clock::now();
            if (!active) break;
            if (now >= next_tick) {
                next_tick = now + tick;
                while (!recent.empty() && recent.front().second <= now) recent.pop_front();
                for (auto it = sessions.begin(); it != sessions.end();) {
                    if (it->second.expired(now)) {
                        it = retire(it, now);
                    } else {
                        it->second.update(now);
                        ++it;
                    }
                }
            }
            if (packet.empty()) continue;
            const auto conv = ikcp_getconv(packet.data());
            if (!valid_datagram(packet, conv, millis(now))) continue;
            const Key key{peer.sin_port, conv};
            auto it = sessions.find(key);
            if (it == sessions.end()) {
                if (packet[4] != push || ikcp_getconv(packet.data() + 12) != 0 || sessions.size() >= max_sessions)
                    continue;
                if (std::any_of(recent.begin(), recent.end(), [&](const auto& item) { return item.first == key; }))
                    continue;
                it = sessions.try_emplace(key, socket, peer, conv, now).first;
            }
            auto& channel = it->second;
            if (channel.expired(now)) continue;
            Response response{};
            try {
                auto wire = channel.input(packet, true, now);
                if (channel.done()) {
                    retire(it, now);
                    continue;
                }
                if (!wire) continue;
                response = dispatch(handler, std::move(*wire));
            } catch (const InvalidEnvelope&) {
                response = {400, {}, "INVALID_REQUEST"};
            }
            channel.reply(response);
        }
    }
};

LocalServer::LocalServer(int port, Handler handler) : impl_(std::make_unique<Impl>(port, std::move(handler))) {}
LocalServer::~LocalServer() { stop(); }

int LocalServer::start() {
    auto& state = *impl_;
    std::lock_guard lock(state.lifecycle);
    if (state.started) throw std::logic_error("local KCP server is single use");
    auto socket = std::make_unique<Udp>();
    const auto port = socket->open(state.port);
    state.active = true;
    try {
        state.worker = std::thread([&state, socket = std::move(socket)] {
            try {
                state.listen(*socket);
            } catch (...) {
                // The application observes running() and shuts down sibling listeners.
            }
            state.active = false;
        });
    } catch (...) {
        state.active = false;
        throw;
    }
    state.started = true;
    return port;
}

void LocalServer::stop() {
    auto& state = *impl_;
    std::lock_guard lock(state.lifecycle);
    state.active = false;
    if (state.worker.joinable()) state.worker.join();
}

bool LocalServer::running() const { return impl_->active.load(); }

Response exchange(int port, const Request& request, std::chrono::milliseconds timeout) {
    if (port < 1 || port > 65535 || timeout < 1ms || timeout > lifetime || !valid_token(request.token) ||
        (request.revision && *request.revision < 0) || request.frame.empty() || request.frame.size() > max_frame)
        throw std::invalid_argument("invalid local KCP request");
    const auto deadline = Clock::now() + timeout;
    IUINT32 conv{};
    if (RAND_bytes(reinterpret_cast<unsigned char*>(&conv), sizeof conv) != 1)
        throw std::runtime_error("cannot allocate KCP conversation");
    if (!conv) conv = 1;

    Udp socket;
    if (socket.open(0) == port) throw std::runtime_error("local KCP port unavailable");
    const auto server = loopback(port);
    Channel client(socket, server, conv, Clock::now());
    client.send(encode(0, request.revision, request.token, request.frame));
    while (Clock::now() < deadline) {
        sockaddr_in peer{};
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (remaining <= 0ms) break;
        auto packet = socket.receive(peer, std::min(tick, remaining));
        const auto now = Clock::now();
        if (now >= deadline) break;
        if (packet.empty() || peer.sin_port != server.sin_port || !valid_datagram(packet, conv, millis(now))) {
            client.update(now);
            continue;
        }
        try {
            auto wire = client.input(packet, false, now);
            if (!wire) continue;
            Response response{static_cast<int>(get(*wire, 4, 2)), revision_of(*wire), wire->substr(header)};
            if (!valid_response(response)) throw InvalidEnvelope{};
            return response;
        } catch (const InvalidEnvelope&) {
            throw std::runtime_error("invalid local KCP response");
        }
    }
    throw std::runtime_error("local KCP request timed out");
}
} // namespace io::xiaohua::kcp
