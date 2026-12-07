#include "loopback_server.hpp"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace islwe::runtime {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
inline NativeSocket to_native(std::uintptr_t s) noexcept {
    return static_cast<NativeSocket>(s);
}
inline bool is_invalid_native(NativeSocket s) noexcept {
    return s == INVALID_SOCKET;
}
inline bool ensure_wsa() {
    static bool initialized = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    return initialized;
}
inline void close_sock(std::uintptr_t& s) noexcept {
    if (s != static_cast<std::uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(s));
        s = static_cast<std::uintptr_t>(INVALID_SOCKET);
    }
}
inline void set_nonblocking(std::uintptr_t s) noexcept {
    u_long mode = 1;
    ioctlsocket(static_cast<SOCKET>(s), FIONBIO, &mode);
}
inline bool last_err_would_block() noexcept {
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK;
}
inline std::string format_socket_error(const char* op) {
    return std::string(op) + " failed (WSA error " + std::to_string(WSAGetLastError()) + ")";
}
#else
using NativeSocket = int;
inline NativeSocket to_native(std::uintptr_t s) noexcept {
    return static_cast<NativeSocket>(s);
}
inline bool is_invalid_native(NativeSocket s) noexcept {
    return s < 0;
}
inline bool ensure_wsa() noexcept {
    return true;
}
inline void close_sock(std::uintptr_t& s) noexcept {
    if (s != static_cast<std::uintptr_t>(-1)) {
        close(static_cast<int>(s));
        s = static_cast<std::uintptr_t>(-1);
    }
}
inline void set_nonblocking(std::uintptr_t s) noexcept {
    const int fl = fcntl(static_cast<int>(s), F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(static_cast<int>(s), F_SETFL, fl | O_NONBLOCK);
    }
}
inline bool last_err_would_block() noexcept {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
inline std::string format_socket_error(const char* op) {
    return std::string(op) + " failed (errno " + std::to_string(errno) + ")";
}
#endif

} // namespace

LoopbackQaServer::~LoopbackQaServer() {
    stop();
}

void LoopbackQaServer::disconnect_client() {
    close_sock(client_sock_);
    recv_buf_.clear();
    send_buf_.clear();
}

void LoopbackQaServer::drain_send_buffer() {
    while (client_sock_ != kInvalidSock && !send_buf_.empty()) {
#ifdef _WIN32
        const int chunk = static_cast<int>(std::min<std::size_t>(send_buf_.size(), 65536u));
        const int sent = send(to_native(client_sock_), send_buf_.data(), chunk, 0);
#else
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#endif
        const ssize_t sent = send(to_native(client_sock_), send_buf_.data(), send_buf_.size(), flags);
#endif
        if (sent > 0) {
            send_buf_.erase(0, static_cast<std::size_t>(sent));
        } else if (sent < 0 && last_err_would_block()) {
            break;
        } else {
            disconnect_client();
            break;
        }
    }
}

bool LoopbackQaServer::start(std::uint16_t port) {
    stop();
    last_error_.clear();
    if (!ensure_wsa()) {
        last_error_ = "WSAStartup failed";
        return false;
    }

    const NativeSocket raw_s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (is_invalid_native(raw_s)) {
        last_error_ = format_socket_error("socket");
        return false;
    }
    std::uintptr_t s = static_cast<std::uintptr_t>(raw_s);

#ifdef _WIN32
    // Prevent another local process from hijacking the loopback port on Windows
    const int exclusive = 1;
    (void)setsockopt(raw_s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                     sizeof(exclusive));
#else
    const int reuse = 1;
    (void)setsockopt(raw_s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif

    // Strictly bind ONLY to 127.0.0.1 (§17)
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(raw_s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        last_error_ = format_socket_error("bind 127.0.0.1");
        close_sock(s);
        return false;
    }
    if (listen(raw_s, 4) != 0) {
        last_error_ = format_socket_error("listen");
        close_sock(s);
        return false;
    }

    sockaddr_in actual{};
#ifdef _WIN32
    int alen = sizeof(actual);
#else
    socklen_t alen = sizeof(actual);
#endif
    if (getsockname(raw_s, reinterpret_cast<sockaddr*>(&actual), &alen) == 0) {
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
    disconnect_client();
    close_sock(listen_sock_);
    active_ = false;
    bound_port_ = 0;
}

void LoopbackQaServer::poll(const CommandHandler& handler) {
    if (!active_) return;

    if (client_sock_ == kInvalidSock) {
        const NativeSocket c = accept(to_native(listen_sock_), nullptr, nullptr);
        if (!is_invalid_native(c)) {
#if !defined(_WIN32) && defined(SO_NOSIGPIPE)
            const int nosig = 1;
            (void)setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
            client_sock_ = static_cast<std::uintptr_t>(c);
            set_nonblocking(client_sock_);
            recv_buf_.clear();
            send_buf_.clear();
        }
    }

    if (client_sock_ == kInvalidSock) return;

    // Drain any previously queued replies first
    drain_send_buffer();
    if (client_sock_ == kInvalidSock) return;

    char buf[1024];
    for (int reads = 0; reads < 16 && client_sock_ != kInvalidSock; ++reads) {
        const auto n = recv(to_native(client_sock_), buf, sizeof(buf), 0);
        if (n > 0) {
            const auto got = static_cast<std::size_t>(n);
            if (got > kMaxRecvBufBytes - recv_buf_.size()) {
                // Reject oversized unterminated line / buffer flood immediately
                disconnect_client();
                return;
            }
            recv_buf_.append(buf, got);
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
                if (reply.size() > kMaxSendBufBytes - send_buf_.size()) {
                    disconnect_client();
                    return;
                }
                send_buf_.append(reply);
                drain_send_buffer();
                if (client_sock_ == kInvalidSock) return;
            }
        } else if (n == 0) {
            disconnect_client();
            return;
        } else {
            if (!last_err_would_block()) {
                // Hard socket error (e.g. ECONNRESET): close so server never wedges
                disconnect_client();
            }
            return;
        }
    }
}

} // namespace islwe::runtime
