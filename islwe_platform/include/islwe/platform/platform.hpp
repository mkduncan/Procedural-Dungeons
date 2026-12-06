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
    // XInput / Gamepad axes [-1.1]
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

[[nodiscard]] constexpr const char* window_backend_name(WindowBackend b) noexcept {
    switch (b) {
    case WindowBackend::Win32:   return "win32";
    case WindowBackend::Xcb:     return "xcb";
    case WindowBackend::Wayland: return "wayland";
    case WindowBackend::None:    return "none";
    }
    return "none";
}

struct NativeWindowHandle {
    WindowBackend backend{WindowBackend::None};
    void* native_window{nullptr};   // HWND on Win32, wl_surface* on Wayland
    void* native_instance{nullptr}; // HINSTANCE on Win32, xcb_connection_t* on XCB, wl_display* on Wayland
    std::uint32_t xcb_window_id{0}; // xcb_window_t on XCB
};

// Abstract device event stream for testable Linux gamepad input (§17.1)
struct GamepadEventReader {
    virtual ~GamepadEventReader() = default;
    // Returns bytes read (>0), 0 on EOF/disconnect, or <0 when no non-blocking event is pending (EAGAIN).
    virtual std::ptrdiff_t read_bytes(void* dst, std::size_t cap) = 0;
};

// Portable wire-compatible Linux /dev/input/js* packet (8 bytes, matches struct js_event)
struct LinuxJsEventPacket {
    std::uint32_t time_ms{0};
    std::int16_t value{0};
    std::uint8_t type{0};
    std::uint8_t number{0};
};
static_assert(sizeof(LinuxJsEventPacket) == 8, "LinuxJsEventPacket must match 8-byte struct js_event");

// Portable wire-compatible 64-bit Linux /dev/input/event* packet (24 bytes, matches struct input_event)
struct LinuxEvdevEventPacket {
    std::int64_t tv_sec{0};
    std::int64_t tv_usec{0};
    std::uint16_t type{0};
    std::uint16_t code{0};
    std::int32_t value{0};
};
static_assert(sizeof(LinuxEvdevEventPacket) == 24, "LinuxEvdevEventPacket must match 24-byte 64-bit struct input_event");

struct EvdevAxisRange {
    std::int32_t min_val{-32768};
    std::int32_t max_val{32767};
};

// Decodes Linux evdev (/dev/input/event*) and legacy joystick (/dev/input/js*) packets into InputState
class LinuxGamepadDecoder {
public:
    static constexpr std::uint8_t kJsEventButton = 0x01u;
    static constexpr std::uint8_t kJsEventAxis   = 0x02u;
    static constexpr std::uint8_t kJsEventInit   = 0x80u;

    static constexpr std::uint16_t kEvKey       = 0x01u;
    static constexpr std::uint16_t kEvAbs       = 0x03u;
    static constexpr std::uint16_t kAbsX        = 0x00u;
    static constexpr std::uint16_t kAbsY        = 0x01u;
    static constexpr std::uint16_t kAbsRx       = 0x03u;
    static constexpr std::uint16_t kAbsRy       = 0x04u;
    static constexpr std::uint16_t kBtnSouth    = 0x130u; // 304 (A / Cross)
    static constexpr std::uint16_t kBtnEast     = 0x131u; // 305 (B / Circle)
    static constexpr std::uint16_t kBtnNorth    = 0x133u; // 307 (X / Triangle)
    static constexpr std::uint16_t kBtnWest     = 0x134u; // 308 (Y / Square)

    void set_evdev_axis_range(std::uint16_t abs_code, std::int32_t min_val, std::int32_t max_val) noexcept;
    void reset() noexcept;

    // Reads all pending events from reader; returns false if reader signaled EOF/disconnect (0 bytes).
    bool poll_js(GamepadEventReader& reader, InputState& input);
    bool poll_evdev(GamepadEventReader& reader, InputState& input);

private:
    static float normalize_axis(std::int32_t v, EvdevAxisRange range) noexcept;
    static void apply_button(InputState& input, int vk, bool down) noexcept;

    std::array<std::int16_t, 8> js_axes_{};
    std::array<float, 4> ev_axes_{}; // lx, ly, rx, ry
    std::array<EvdevAxisRange, 6> ev_ranges_{{
        {-32768, 32767}, {-32768, 32767}, {-32768, 32767},
        {-32768, 32767}, {-32768, 32767}, {-32768, 32767}
    }};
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
#ifndef _WIN32
    void* linux_state_{nullptr};
#endif
    InputState input_{};
};

} // namespace islwe::platform
