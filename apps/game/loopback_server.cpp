#include "loopback_server.hpp"

#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace islwe::runtime {

namespace {

#ifdef _WIN32
inline bool ensure_wsa() {
    static bool initialized = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    return initialized;
}
inline void close_sock(std::uintptr_t& s) {
    if (s != static_cast<std::uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(s));
        s = static_cast<std::uintptr_t>(INVALID_SOCKET);
    }
}
inline void set_nonblocking(std::uintptr_t s) {
    u_long mode = 1;
    ioctlsocket(static_cast<SOCKET>(s), FIONBIO, &mode);
}
#else
inline bool ensure_wsa() { return true; }
inline void close_sock(std::uintptr_t& s) {
    if (s != static_cast<std::uintptr_t>(-1)) {
        close(static_cast<int>(s));
        s = static_cast<std::uintptr_t>(-1);
    }
}
inline void set_nonblocking(std::uintptr_t s) {
    int fl = fcntl(static_cast<int>(s), F_GETFL, 0);
    fcntl(static_cast<int>(s), F_SETFL, fl | O_NONBLOCK);
}
#endif

} // namespace

LoopbackQaServer::~LoopbackQaServer() {
    stop();
}

bool LoopbackQaServer::start(std::uint16_t port) {
    stop();
    if (!ensure_wsa()) return false;

    const auto s = static_cast<std::uintptr_t>(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
#ifdef _WIN32
    if (s == static_cast<std::uintptr_t>(INVALID_SOCKET)) return false;
#else
    if (static_cast<int>(s) < 0) return false;
#endif

    int reuse = 1;
    setsockopt(static_cast<int>(s), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    // Strictly bind ONLY to 127.0.0.1 (§17)
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(static_cast<int>(s), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(static_cast<int>(s), 4) != 0)
    {
        auto tmp = s;
        close_sock(tmp);
        return false;
    }

    sockaddr_in actual{};
#ifdef _WIN32
    int alen = sizeof(actual);
#else
    socklen_t alen = sizeof(actual);
#endif
    if (getsockname(static_cast<int>(s), reinterpret_cast<sockaddr*>(&actual), &alen) == 0) {
        bound_port_ = ntohs(actual.sin_port);
    } else {
        bound_port_ = port;
    }

    set_nonblocking(s);
    listen_sock_ = s;
    active_ = true;
    return true;
}

void LoopbackQaServer::stop() {
    close_sock(client_sock_);
    close_sock(listen_sock_);
    recv_buf_.clear();
    active_ = false;
    bound_port_ = 0;
}

void LoopbackQaServer::poll(const CommandHandler& handler) {
    if (!active_) return;

#ifdef _WIN32
    const auto invalid = static_cast<std::uintptr_t>(INVALID_SOCKET);
#else
    const auto invalid = static_cast<std::uintptr_t>(-1);
#endif

    if (client_sock_ == invalid) {
        const auto c = static_cast<std::uintptr_t>(accept(static_cast<int>(listen_sock_), nullptr, nullptr));
        if (c != invalid) {
            set_nonblocking(c);
            client_sock_ = c;
            recv_buf_.clear();
        }
    }

    if (client_sock_ == invalid) return;

    char buf[1024];
    const auto n = recv(static_cast<int>(client_sock_), buf, sizeof(buf), 0);
    if (n > 0) {
        recv_buf_.append(buf, static_cast<std::size_t>(n));
        std::size_t nl = 0;
        while ((nl = recv_buf_.find('\n')) != std::string::npos) {
            std::string line = recv_buf_.substr(0, nl);
            recv_buf_.erase(0, nl + 1u);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;

            auto parsed = parse_json(line);
            JsonValue resp = JsonValue::object();
            if (!parsed || !parsed->is_object()) {
                resp["ok"] = false;
                resp["error"] = "invalid_ndjson";
            } else if (handler) {
                resp = handler(*parsed);
            } else {
                resp["ok"] = true;
            }
            const std::string reply = resp.to_canonical_json() + "\n";
#ifdef _WIN32
            (void)send(static_cast<int>(client_sock_), reply.data(), static_cast<int>(reply.size()), 0);
#else
            (void)send(static_cast<int>(client_sock_), reply.data(), reply.size(), 0);
#endif
        }
    } else if (n == 0) {
        close_sock(client_sock_);
    }
}

} // namespace islwe::runtime
