#pragma once

#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace islwe::platform {

struct WindowConfig {
    std::string title{"ISLWE"};
    std::uint32_t width{1440};
    std::uint32_t height{900};
    bool video{true};       // False cleanly bypasses OS window creation (§17)
    bool resizable{true};
};

struct InputState {
    std::array<bool, 256> keys{};
    std::array<bool, 256> keys_pressed{};
    float mouse_x{0.0f};
    float mouse_y{0.0f};
    float raw_mouse_dx{0.0f}; // From WM_INPUT HID 0x01/0x02 raw mouse deltas (§17)
    float raw_mouse_dy{0.0f};
    bool lmb_down{false};
    bool lmb_pressed{false};
    bool rmb_down{false};
    bool rmb_pressed{false};
    bool mouse_captured{false};
    // XInput / Gamepad axes [-1..1]
    float pad_lx{0.0f};
    float pad_ly{0.0f};
    float pad_rx{0.0f};
    float pad_ry{0.0f};
    bool pad_connected{false};
    bool quit_requested{false};
};

enum class WindowBackend : std::uint8_t {
    None = 0,
    Win32 = 1,
    Xcb = 2,
    Wayland = 3,
};

struct NativeWindowHandle {
    WindowBackend backend{WindowBackend::None};
    void* native_window{nullptr};   // HWND on Win32, wl_surface* on Wayland
    void* native_instance{nullptr}; // HINSTANCE on Win32, xcb_connection_t* on XCB, wl_display* on Wayland
    std::uint32_t xcb_window_id{0}; // xcb_window_t on XCB
};

// Native OS Windowing, HID Raw Mouse, XInput Gamepad & High-Res Monotonic Timing (§17)
class Platform {
public:
    Platform() = default;
    ~Platform();

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    bool init(const WindowConfig& cfg);
    void shutdown();

    void poll_events();
    void set_mouse_capture(bool capture);
    void set_title(std::string_view title);

    [[nodiscard]] bool has_window() const noexcept { return has_window_; }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] NativeWindowHandle native_handle() const noexcept { return handle_; }
    [[nodiscard]] const InputState& input() const noexcept { return input_; }
    [[nodiscard]] InputState& mutable_input() noexcept { return input_; }

    // Monotonic high-resolution timestamp in microseconds
    [[nodiscard]] static std::uint64_t monotonic_time_us() noexcept;

    // Platform virtual-key helpers (portable ASCII uppercase / special codes)
    static constexpr int kKeyEscape = 0x1B;
    static constexpr int kKeyTab    = 0x09;
    static constexpr int kKeySpace  = 0x20;
    static constexpr int kKeyShift  = 0x10;
    static constexpr int kKeyCtrl   = 0x11;
    static constexpr int kKeyF1     = 0x70;
    static constexpr int kKeyF2     = 0x71;
    static constexpr int kKeyF3     = 0x72;
    static constexpr int kKeyF12    = 0x7B;

private:
    bool has_window_{false};
    std::uint32_t width_{1440};
    std::uint32_t height_{900};
    NativeWindowHandle handle_{};
    void* linux_state_{nullptr};
    InputState input_{};
};

} // namespace islwe::platform
