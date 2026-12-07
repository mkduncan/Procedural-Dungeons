#pragma once

#include "islwe/core/utf8_json.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace islwe::runtime {

// Loopback NDJSON QA Automation Server strictly bound to 127.0.0.1 (§17)
// Accepts: move, look, stance, hammer_tap, sluice, blaze, interact, pause, status
class LoopbackQaServer {
public:
    using CommandHandler = std::function<JsonValue(const JsonValue& cmd)>;

    static constexpr std::size_t kMaxRecvBufBytes = 65536u;  // 64 KiB cap (§17, security hardening)
    static constexpr std::size_t kMaxSendBufBytes = 262144u; // 256 KiB queued reply cap

    LoopbackQaServer() = default;
    ~LoopbackQaServer();

    bool start(std::uint16_t port);
    void stop();
    void poll(const CommandHandler& handler);

    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] bool has_client() const noexcept { return client_sock_ != kInvalidSock; }
    [[nodiscard]] std::uint16_t bound_port() const noexcept { return bound_port_; }
    [[nodiscard]] const std::string& last_error() const noexcept { return last_error_; }

private:
    static constexpr std::uintptr_t kInvalidSock = static_cast<std::uintptr_t>(-1);

    void disconnect_client();
    void drain_send_buffer();

    bool active_{false};
    std::uint16_t bound_port_{0};
    std::uintptr_t listen_sock_{kInvalidSock};
    std::uintptr_t client_sock_{kInvalidSock};
    std::string recv_buf_;
    std::string send_buf_;
    std::string last_error_;
};

} // namespace islwe::runtime
