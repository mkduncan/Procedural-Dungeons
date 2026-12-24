#pragma once

#include "islwe/core/utf8_json.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace islwe::runtime {

class InfiniteWorldStreamer;
struct FpsControllerState;

// Live game QA command dispatch state shared by islwe_game and Gate 6 integration tests (§16.2.1, 3.T)
struct QaDispatchContext {
    world::World* world{nullptr};
    InfiniteWorldStreamer* streamer{nullptr};
    FpsControllerState* fps_ctrl{nullptr};
    float* lx{nullptr};
    float* ly{nullptr};
    float* lz{nullptr};
    float* prev_lx{nullptr};
    float* prev_ly{nullptr};
    float* prev_lz{nullptr};
    float* yaw{nullptr};
    float* pitch{nullptr};
    float* look_dx{nullptr};
    float* look_dy{nullptr};
    float* look_dz{nullptr};
    bool* paused{nullptr};
    bool menu_open{false};
    bool startup_continue_prompt{false};
    std::uint64_t frame_num{0};
    std::uint64_t autosave_count{0};
    bool mouse_captured{false};
    bool controls_hint_visible{false};
    bool frametime_overlay_visible{false};
    std::uint64_t frametime_p50_us{0u};
    std::uint64_t frametime_p99_us{0u};
    std::uint64_t frametime_max_us{0u};
    std::uint64_t frametime_window_frames{0u};
    std::string frametime_overlay_text{};
    std::string last_caption{};
    std::string continue_message{};
    std::string gpu_message{};
    std::uint32_t scene_width{0}; // Width that the 3D scene is drawn at before it is scaled to the window
    bool* qa_stance_override{nullptr};
    bool* qa_crouch{nullptr};
    bool* qa_crawl{nullptr};
    std::function<void(const std::string&)> on_caption;
    std::function<void(bool hollow_behind, float wall_thickness_m, float echo_distance_m)> on_hammer_tap;
    std::function<void()> on_sluice_toggle;
    std::function<bool(const std::string&)> on_request_screenshot;
    std::function<bool()> on_toggle_frametime;
};

[[nodiscard]] JsonValue dispatch_qa_command(const JsonValue& cmd, QaDispatchContext& ctx);

// Loopback NDJSON QA Automation Server strictly bound to 127.0.0.1 (§16.2.1)
// Accepts: move, look, stance, hammer_tap, sluice, blaze, interact, pause, status
class LoopbackQaServer {
public:
    using CommandHandler = std::function<JsonValue(const JsonValue& cmd)>;

    static constexpr std::size_t kMaxRecvBufBytes = 65536u;  // 64 KiB cap (§16.2.1, security hardening)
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
