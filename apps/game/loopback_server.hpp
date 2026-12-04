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

    LoopbackQaServer() = default;
    ~LoopbackQaServer();

    bool start(std::uint16_t port);
    void stop();
    void poll(const CommandHandler& handler);

    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] std::uint16_t bound_port() const noexcept { return bound_port_; }

private:
    bool active_{false};
    std::uint16_t bound_port_{0};
    std::uintptr_t listen_sock_{static_cast<std::uintptr_t>(-1)};
    std::uintptr_t client_sock_{static_cast<std::uintptr_t>(-1)};
    std::string recv_buf_;
};

} // namespace islwe::runtime
