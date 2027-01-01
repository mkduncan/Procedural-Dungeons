#pragma once

#include "islwe/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace islwe::platform {

struct WindowConfig {
    std::string title{"Procedural Dungeons"};
    std::uint32_t width{1440};
    std::uint32_t height{900};
    bool video{true}; // False cleanly bypasses OS window creation (§15.6)
    bool resizable{true};
};

struct InputState {
    std::array<bool, 256> keys{};
    std::array<bool, 256> keys_pressed{};
    std::array<std::uint8_t, 32> pressed_in_order{}; // The same keys as they came, for what is typed
    std::size_t pressed_count{0};
    float mouse_x{0.0f};
    float mouse_y{0.0f};
    float raw_mouse_dx{0.0f}; // From WM_INPUT HID 0x01/0x02 or Wayland relative-pointer (§15.6)
    float raw_mouse_dy{0.0f};
    bool lmb_down{false};
    bool lmb_pressed{false};
    bool rmb_down{false};
    bool rmb_pressed{false};
    bool mmb_down{false};
    bool mmb_pressed{false};
    bool mouse_captured{false};
    // XInput / Gamepad axes [-1, 1] and analog triggers [0, 1]
    float pad_lx{0.0f};
    float pad_ly{0.0f};
    float pad_rx{0.0f};
    float pad_ry{0.0f};
    float pad_lt{0.0f};
    float pad_rt{0.0f};
    bool pad_connected{false};
    std::array<bool, 256>
        pad_keys_down{}; // Tracks VKs currently held by gamepad so release never sticks or clobbers keyboard (D4)
    bool quit_requested{false};

    void press(int vk) noexcept {
        keys_pressed[static_cast<std::size_t>(vk)] = true;
        if (pressed_count < pressed_in_order.size()) pressed_in_order[pressed_count++] = static_cast<std::uint8_t>(vk);
    }
};

// Shared Gamepad Button -> Portable VK mapping table (Win32 XInput & Linux evdev/js0) (§15.6.1, AP7-A3, AP7-B11)
struct GamepadButtonMap {
    int south_vk{0x20}; // A / Cross -> Space (Jump)
    int east_vk{'C'};   // B / Circle -> Crouch
    int west_vk{'E'};   // X / Square -> Interact
    int north_vk{'L'};  // Y / Triangle -> Lantern
    int rb_vk{'H'};     // RB / R1 -> Survey Hammer
    int lb_vk{'R'};     // LB / L1 -> Excavate
    int rt_vk{'H'};     // RT / R2 -> Survey Hammer
    int lt_vk{'L'};     // LT / L2 -> Lantern
};

// Portable XInput wButtons bitmask constants (matches Windows <xinput.h>)
inline constexpr std::uint16_t kXInputBtnLB = 0x0100u;
inline constexpr std::uint16_t kXInputBtnRB = 0x0200u;
inline constexpr std::uint16_t kXInputBtnA = 0x1000u;
inline constexpr std::uint16_t kXInputBtnB = 0x2000u;
inline constexpr std::uint16_t kXInputBtnX = 0x4000u;
inline constexpr std::uint16_t kXInputBtnY = 0x8000u;

// Portable cross-platform key mappers (testable on every OS) (§15.6.1, AP7-B10, AP7-E23)
[[nodiscard]] int map_evdev_key_to_vk(std::uint32_t ev_key) noexcept;
[[nodiscard]] int map_x11_keysym_to_vk(std::uint32_t sym) noexcept;
[[nodiscard]] int map_win32_vk(std::uint32_t vk) noexcept;

// Portable XInput state decoder (sticks + buttons + triggers through shared GamepadButtonMap) (AP7-A3)
void decode_xinput_gamepad_state(std::uint16_t w_buttons, std::uint8_t b_left_trigger, std::uint8_t b_right_trigger,
                                 std::int16_t thumb_lx, std::int16_t thumb_ly, std::int16_t thumb_rx,
                                 std::int16_t thumb_ry, const GamepadButtonMap& map, InputState& input) noexcept;

// Telemetry for raw pointer/mouse input packets recorded across a Platform lifetime (§15.6).
struct RawMouseTelemetry {
    static constexpr std::size_t kMaxTrackedDevices = 16u;
    std::uint64_t abs_packets{0};
    std::uint64_t rel_packets{0};
    std::array<std::uintptr_t, kMaxTrackedDevices> device_handles{};
    std::uint32_t device_handle_count{0};

    void record_device(std::uintptr_t handle) noexcept;
    [[nodiscard]] std::string format_device_handles() const;
};

// Portable Win32 WM_INPUT (RIM_TYPEMOUSE) decoder handling both relative counts and MOUSE_MOVE_ABSOLUTE
// packets from Precision Touchpads / digitizers / remote pointers (§15.6).
struct Win32RawMouseDecoder {
    static constexpr std::uint16_t kFlagMoveAbsolute = 0x0001u;      // MOUSE_MOVE_ABSOLUTE
    static constexpr std::uint16_t kFlagVirtualDesktop = 0x0002u;    // MOUSE_VIRTUAL_DESKTOP
    static constexpr std::uint16_t kFlagAttributesChanged = 0x0004u; // MOUSE_ATTRIBUTES_CHANGED
    static constexpr std::uint64_t kGapReseedUs = 100'000u;          // 100 ms lift-and-retouch re-seed gap

    bool has_last_abs{false};
    bool has_last_abs_time{false};
    bool last_abs_virtual_desktop{false};
    std::uintptr_t last_abs_device{0};
    float last_abs_x{0.0f};
    float last_abs_y{0.0f};
    std::uint64_t last_abs_time_us{0};
    RawMouseTelemetry telemetry{};

    void reset() noexcept;
    void reset_all() noexcept;
    void feed_raw_mouse(std::uintptr_t device_id, std::uint16_t us_flags, std::int32_t last_x, std::int32_t last_y,
                        std::int32_t primary_w, std::int32_t primary_h, std::int32_t virtual_w, std::int32_t virtual_h,
                        InputState& out, std::uint64_t now_us = 0u) noexcept;
};

enum class WindowBackend : std::uint8_t {
    None = 0,
    Win32 = 1,
    Xcb = 2,
    Wayland = 3,
};

[[nodiscard]] constexpr const char* window_backend_name(WindowBackend b) noexcept {
    switch (b) {
    case WindowBackend::Win32:
        return "win32";
    case WindowBackend::Xcb:
        return "xcb";
    case WindowBackend::Wayland:
        return "wayland";
    case WindowBackend::None:
        return "none";
    }
    return "none";
}

struct NativeWindowHandle {
    WindowBackend backend{WindowBackend::None};
    void* native_window{nullptr};   // HWND on Win32, wl_surface* on Wayland
    void* native_instance{nullptr}; // HINSTANCE on Win32, xcb_connection_t* on XCB, wl_display* on Wayland
    std::uint32_t xcb_window_id{0}; // xcb_window_t on XCB
};

// Abstract device event stream for testable Linux gamepad input (§15.6.1)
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
static_assert(sizeof(LinuxEvdevEventPacket) == 24,
              "LinuxEvdevEventPacket must match 24-byte 64-bit struct input_event");

struct EvdevAxisRange {
    std::int32_t min_val{-32768};
    std::int32_t max_val{32767};
};

// Classifies a Linux /dev/input/js* device from its JSIOCGAXES / JSIOCGBUTTONS / JSIOCGBTNMAP
// metadata, rejecting synthetic mice/tablets (BTN_MOUSE / BTN_DIGI) and accelerometers that Linux
// joydev exposes as /dev/input/js0 without gamepad or joystick buttons.
[[nodiscard]] bool is_linux_js_gamepad_device(std::uint8_t num_axes, std::uint8_t num_buttons,
                                              const std::uint16_t* btn_map, std::size_t btn_map_count) noexcept;

// Decodes Linux evdev (/dev/input/event*) and legacy joystick (/dev/input/js*) packets into InputState
class LinuxGamepadDecoder {
public:
    static constexpr std::uint8_t kJsEventButton = 0x01u;
    static constexpr std::uint8_t kJsEventAxis = 0x02u;
    static constexpr std::uint8_t kJsEventInit = 0x80u;

    static constexpr std::uint16_t kEvKey = 0x01u;
    static constexpr std::uint16_t kEvAbs = 0x03u;
    static constexpr std::uint16_t kAbsX = 0x00u;
    static constexpr std::uint16_t kAbsY = 0x01u;
    static constexpr std::uint16_t kAbsZ = 0x02u; // Left Trigger
    static constexpr std::uint16_t kAbsRx = 0x03u;
    static constexpr std::uint16_t kAbsRy = 0x04u;
    static constexpr std::uint16_t kAbsRz = 0x05u;     // Right Trigger
    static constexpr std::uint16_t kBtnSouth = 0x130u; // 304 (A / Cross)
    static constexpr std::uint16_t kBtnEast = 0x131u;  // 305 (B / Circle)
    static constexpr std::uint16_t kBtnNorth = 0x133u; // 307 (X / Square on Linux evdev)
    static constexpr std::uint16_t kBtnWest = 0x134u;  // 308 (Y / Triangle on Linux evdev)
    static constexpr std::uint16_t kBtnTL = 0x136u;    // 310 (LB / L1)
    static constexpr std::uint16_t kBtnTR = 0x137u;    // 311 (RB / R1)

    void set_evdev_axis_range(std::uint16_t abs_code, std::int32_t min_val, std::int32_t max_val) noexcept;
    void set_button_map(const GamepadButtonMap& map) noexcept { button_map_ = map; }
    void reset() noexcept;

    // Reads all pending events from reader; returns false if reader signaled EOF/disconnect (0 bytes).
    bool poll_js(GamepadEventReader& reader, InputState& input);
    bool poll_evdev(GamepadEventReader& reader, InputState& input);

private:
    static float normalize_axis(std::int32_t v, EvdevAxisRange range) noexcept;
    static float normalize_trigger(std::int32_t v, EvdevAxisRange range) noexcept;
    static void apply_button(InputState& input, int vk, bool down) noexcept;

    GamepadButtonMap button_map_{};
    bool prev_lt_down_{false};
    bool prev_rt_down_{false};
    std::array<std::int16_t, 8> js_axes_{};
    std::array<float, 6> ev_axes_{}; // lx, ly, rx, ry, lt, rt
    std::array<EvdevAxisRange, 6> ev_ranges_{
        {{-32768, 32767}, {-32768, 32767}, {0, 255}, {-32768, 32767}, {-32768, 32767}, {0, 255}}};
};

// Native OS Windowing, HID Raw Mouse, XInput Gamepad & High-Res Monotonic Timing (§15.6)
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
    void set_fullscreen(bool fullscreen);
    void set_gamepad_button_map(const GamepadButtonMap& map) noexcept;

    [[nodiscard]] bool has_window() const noexcept { return has_window_; }
    [[nodiscard]] bool is_fullscreen() const noexcept { return fullscreen_; }
    [[nodiscard]] float dpi_scale() const noexcept { return dpi_scale_; }
    [[nodiscard]] std::uint32_t display_refresh_hz() const noexcept;
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] NativeWindowHandle native_handle() const noexcept { return handle_; }
    [[nodiscard]] const InputState& input() const noexcept { return input_; }
    [[nodiscard]] InputState& mutable_input() noexcept { return input_; }
    [[nodiscard]] const RawMouseTelemetry& raw_mouse_telemetry() const noexcept { return win32_raw_mouse_.telemetry; }
    void record_linux_rel_mouse_packet(std::uintptr_t device_id = 1u) noexcept;
    void feed_win32_raw_mouse(std::uintptr_t device_id, std::uint16_t us_flags, std::int32_t last_x,
                              std::int32_t last_y, std::int32_t primary_w, std::int32_t primary_h,
                              std::int32_t virtual_w, std::int32_t virtual_h, std::uint64_t now_us = 0u) noexcept;
    void reset_win32_raw_mouse() noexcept;
#ifdef _WIN32
    [[nodiscard]] std::uint64_t unwrap_win32_msg_time_us(std::uint32_t msg_ms) noexcept;
#endif

    // Monotonic high-resolution timestamp in microseconds
    [[nodiscard]] static std::uint64_t monotonic_time_us() noexcept;

    // Platform virtual-key helpers (portable ASCII uppercase / Win32-safe OEM codes, never colliding with VK_LWIN)
    static constexpr int kKeyBackspace = 0x08;
    static constexpr int kKeyTab = 0x09;
    static constexpr int kKeyEnter = 0x0D;
    static constexpr int kKeyShift = 0x10;
    static constexpr int kKeyCtrl = 0x11;
    static constexpr int kKeyAlt = 0x12;
    static constexpr int kKeyEscape = 0x1B;
    static constexpr int kKeySpace = 0x20;
    static constexpr int kKeyF1 = 0x70;
    static constexpr int kKeyF2 = 0x71;
    static constexpr int kKeyF3 = 0x72;
    static constexpr int kKeyF4 = 0x73;
    static constexpr int kKeyF5 = 0x74;
    static constexpr int kKeyF6 = 0x75;
    static constexpr int kKeyF9 = 0x78;
    static constexpr int kKeyF12 = 0x7B;
    static constexpr int kKeyEquals = 0xBB;
    static constexpr int kKeyComma = 0xBC;
    static constexpr int kKeyMinus = 0xBD;
    static constexpr int kKeyPeriod = 0xBE;
    static constexpr int kKeySlash = 0xBF;
    static constexpr int kKeyBracketLeft = 0xDB;  // Portable '[' (never collides with Win32 VK_LWIN 0x5B!)
    static constexpr int kKeyBracketRight = 0xDD; // Portable ']' (never collides with Win32 VK_APPS 0x5D!)

private:
    bool has_window_{false};
    bool fullscreen_{false};
    float dpi_scale_{1.0f};
    std::uint32_t width_{1440};
    std::uint32_t height_{900};
    NativeWindowHandle handle_{};
    GamepadButtonMap pad_button_map_{};
#ifdef _WIN32
    std::int32_t windowed_x_{0};
    std::int32_t windowed_y_{0};
    std::int32_t windowed_w_{1440};
    std::int32_t windowed_h_{900};
    std::uint32_t windowed_style_{0};
    bool has_last_win32_msg_time_{false};
    std::uint32_t last_win32_msg_time_ms_{0};
    std::uint64_t unwrapped_win32_msg_time_us_{0};
#else
    void* linux_state_{nullptr};
#endif
    Win32RawMouseDecoder win32_raw_mouse_{};
    InputState input_{};
};

// Fatal startup error dialog policy & OS prompt (safe no-op when suppressed or in CI / non-Win32)
[[nodiscard]] bool should_suppress_fatal_dialog(bool non_interactive_flag, bool env_no_messagebox,
                                                bool env_ci) noexcept;
bool show_fatal_error_dialog(std::string_view title, std::string_view message, bool suppress_ui = false);

} // namespace islwe::platform
