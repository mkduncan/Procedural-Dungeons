#include "islwe/platform/platform.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>

#include <xinput.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef ISLWE_HAS_LINUX_EVDEV
#include <linux/input.h>
#endif
#ifdef ISLWE_HAS_LINUX_JOYSTICK
#include <linux/joystick.h>
#endif
#ifdef ISLWE_HAS_XCB
#include <xcb/xcb.h>
#endif
#ifdef ISLWE_HAS_WAYLAND
#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
#include "pointer-constraints-unstable-v1-client-protocol.h"
#include "relative-pointer-unstable-v1-client-protocol.h"
#endif
#endif
#endif

namespace islwe::platform {

namespace {

inline void apply_pad_vk_button(InputState& input, int vk, bool down) noexcept {
    if (vk <= 0 || vk >= 256) return;
    const auto idx = static_cast<std::size_t>(vk);
    if (down && !input.keys[idx]) {
        input.keys_pressed[idx] = true;
    }
    input.keys[idx] = down;
}

} // namespace

// Portable cross-platform virtual-key mappers (§15.6.1, AP7-B10, AP7-E23)
int map_win32_vk(std::uint32_t vk) noexcept {
    // Reject Windows/Menu keys (0x5B=VK_LWIN, 0x5C=VK_RWIN, 0x5D=VK_APPS) so they NEVER collide with '['/']'!
    if (vk == 0x5Bu || vk == 0x5Cu || vk == 0x5Du) return 0;
    if (vk == 0xA0u || vk == 0xA1u) return Platform::kKeyShift;                  // VK_LSHIFT/VK_RSHIFT
    if (vk == 0xA2u || vk == 0xA3u) return Platform::kKeyCtrl;                   // VK_LCONTROL/VK_RCONTROL
    if (vk == 0xA4u || vk == 0xA5u) return Platform::kKeyAlt;                    // VK_LMENU/VK_RMENU
    if (vk >= 0x60u && vk <= 0x69u) return static_cast<int>('0' + (vk - 0x60u)); // VK_NUMPAD0..9
    if (vk < 256u) return static_cast<int>(vk);
    return 0;
}

int map_evdev_key_to_vk(std::uint32_t ev_key) noexcept {
    switch (ev_key) {
    case 1:
        return Platform::kKeyEscape;
    case 2:
        return '1';
    case 3:
        return '2';
    case 4:
        return '3';
    case 5:
        return '4';
    case 6:
        return '5';
    case 7:
        return '6';
    case 8:
        return '7';
    case 9:
        return '8';
    case 10:
        return '9';
    case 11:
        return '0';
    case 12:
        return Platform::kKeyMinus;
    case 13:
        return Platform::kKeyEquals;
    case 14:
        return Platform::kKeyBackspace;
    case 15:
        return Platform::kKeyTab;
    case 16:
        return 'Q';
    case 17:
        return 'W';
    case 18:
        return 'E';
    case 19:
        return 'R';
    case 20:
        return 'T';
    case 21:
        return 'Y';
    case 22:
        return 'U';
    case 23:
        return 'I';
    case 24:
        return 'O';
    case 25:
        return 'P';
    case 26:
        return Platform::kKeyBracketLeft;
    case 27:
        return Platform::kKeyBracketRight;
    case 28:
    case 96:
        return Platform::kKeyEnter;
    case 29:
    case 97:
        return Platform::kKeyCtrl;
    case 30:
        return 'A';
    case 31:
        return 'S';
    case 32:
        return 'D';
    case 33:
        return 'F';
    case 34:
        return 'G';
    case 35:
        return 'H';
    case 36:
        return 'J';
    case 37:
        return 'K';
    case 38:
        return 'L';
    case 42:
    case 54:
        return Platform::kKeyShift;
    case 44:
        return 'Z';
    case 45:
        return 'X';
    case 46:
        return 'C';
    case 47:
        return 'V';
    case 48:
        return 'B';
    case 49:
        return 'N';
    case 50:
        return 'M';
    case 51:
        return Platform::kKeyComma;
    case 52:
        return Platform::kKeyPeriod;
    case 53:
        return Platform::kKeySlash;
    case 56:
    case 100:
        return Platform::kKeyAlt;
    case 57:
        return Platform::kKeySpace;
    case 59:
    case 60:
    case 61:
    case 62:
    case 63:
    case 64:
    case 65:
    case 66:
    case 67:
    case 68:
        return Platform::kKeyF1 + static_cast<int>(ev_key - 59u);
    case 71:
        return '7';
    case 72:
        return '8';
    case 73:
        return '9';
    case 74:
        return Platform::kKeyMinus;
    case 75:
        return '4';
    case 76:
        return '5';
    case 77:
        return '6';
    case 78:
        return Platform::kKeyEquals;
    case 79:
        return '1';
    case 80:
        return '2';
    case 81:
        return '3';
    case 82:
        return '0';
    case 83:
        return Platform::kKeyPeriod;
    case 87:
        return 0x7A; // F11
    case 88:
        return Platform::kKeyF12;
    case 103:
        return 0x26; // Up
    case 105:
        return 0x25; // Left
    case 106:
        return 0x27; // Right
    case 108:
        return 0x28; // Down
    default:
        return 0;
    }
}

int map_x11_keysym_to_vk(std::uint32_t sym) noexcept {
    if (sym >= 'a' && sym <= 'z') return static_cast<int>(sym - 'a' + 'A');
    if ((sym >= 'A' && sym <= 'Z') || (sym >= '0' && sym <= '9') || sym == ' ') {
        return static_cast<int>(sym);
    }
    switch (sym) {
    case '[':
        return Platform::kKeyBracketLeft;
    case ']':
        return Platform::kKeyBracketRight;
    case '-':
    case 0xFFADu:
        return Platform::kKeyMinus;
    case '=':
    case '+':
    case 0xFFABu:
        return Platform::kKeyEquals;
    case ',':
        return Platform::kKeyComma;
    case '.':
    case 0xFFAEu:
        return Platform::kKeyPeriod;
    case '/':
    case 0xFFAFu:
        return Platform::kKeySlash;
    case 0xFF08u:
        return Platform::kKeyBackspace;
    case 0xFF0Du:
    case 0xFF8Du:
        return Platform::kKeyEnter;
    case 0xFF1Bu:
        return Platform::kKeyEscape;
    case 0xFF09u:
        return Platform::kKeyTab;
    case 0xFFE1u:
    case 0xFFE2u:
        return Platform::kKeyShift;
    case 0xFFE3u:
    case 0xFFE4u:
        return Platform::kKeyCtrl;
    case 0xFFE9u:
    case 0xFFEAu:
        return Platform::kKeyAlt;
    case 0xFF51u:
        return 0x25; // Left
    case 0xFF52u:
        return 0x26; // Up
    case 0xFF53u:
        return 0x27; // Right
    case 0xFF54u:
        return 0x28; // Down
    default:
        if (sym >= 0xFFBEu && sym <= 0xFFC9u) {
            return Platform::kKeyF1 + static_cast<int>(sym - 0xFFBEu);
        }
        if (sym >= 0xFFB0u && sym <= 0xFFB9u) {
            return static_cast<int>('0' + (sym - 0xFFB0u));
        }
        return 0;
    }
}

void decode_xinput_gamepad_state(std::uint16_t w_buttons, std::uint8_t b_left_trigger, std::uint8_t b_right_trigger,
                                 std::int16_t thumb_lx, std::int16_t thumb_ly, std::int16_t thumb_rx,
                                 std::int16_t thumb_ry, const GamepadButtonMap& map, InputState& input) noexcept {
    constexpr int kLeftDz = 7849;
    constexpr int kRightDz = 8689;
    constexpr std::uint8_t kTrigThresh = 30u;

    auto norm_axis = [](std::int16_t v, int dz) noexcept -> float {
        const int iv = static_cast<int>(v);
        if (std::abs(iv) < dz) return 0.0f;
        return std::clamp(static_cast<float>(iv) / 32767.0f, -1.0f, 1.0f);
    };

    input.pad_connected = true;
    input.pad_lx = norm_axis(thumb_lx, kLeftDz);
    input.pad_ly = norm_axis(thumb_ly, kLeftDz);
    input.pad_rx = norm_axis(thumb_rx, kRightDz);
    input.pad_ry = norm_axis(thumb_ry, kRightDz);
    input.pad_lt =
        (b_left_trigger > kTrigThresh)
            ? std::clamp(static_cast<float>(b_left_trigger - kTrigThresh) / (255.0f - kTrigThresh), 0.0f, 1.0f)
            : 0.0f;
    input.pad_rt =
        (b_right_trigger > kTrigThresh)
            ? std::clamp(static_cast<float>(b_right_trigger - kTrigThresh) / (255.0f - kTrigThresh), 0.0f, 1.0f)
            : 0.0f;

    std::array<bool, 256> pad_vk_down{};
    std::array<bool, 256> pad_vk_mapped{};
    auto mark = [&](int vk, bool down) noexcept {
        if (vk <= 0 || vk >= 256) return;
        pad_vk_mapped[static_cast<std::size_t>(vk)] = true;
        if (down) pad_vk_down[static_cast<std::size_t>(vk)] = true;
    };
    mark(map.south_vk, (w_buttons & kXInputBtnA) != 0u);
    mark(map.east_vk, (w_buttons & kXInputBtnB) != 0u);
    mark(map.west_vk, (w_buttons & kXInputBtnX) != 0u);
    mark(map.north_vk, (w_buttons & kXInputBtnY) != 0u);
    mark(map.rb_vk, (w_buttons & kXInputBtnRB) != 0u);
    mark(map.lb_vk, (w_buttons & kXInputBtnLB) != 0u);
    mark(map.rt_vk, b_right_trigger >= 120u);
    mark(map.lt_vk, b_left_trigger >= 120u);

    for (std::size_t vk = 1; vk < 256u; ++vk) {
        if (pad_vk_mapped[vk] && pad_vk_down[vk]) {
            apply_pad_vk_button(input, static_cast<int>(vk), true);
            input.pad_keys_down[vk] = true;
        } else if (input.pad_keys_down[vk]) {
            apply_pad_vk_button(input, static_cast<int>(vk), false);
            input.pad_keys_down[vk] = false;
        }
    }
}

void RawMouseTelemetry::record_device(std::uintptr_t handle) noexcept {
    for (std::uint32_t i = 0; i < device_handle_count; ++i) {
        if (device_handles[i] == handle) return;
    }
    if (device_handle_count < kMaxTrackedDevices) {
        device_handles[device_handle_count++] = handle;
    }
}

std::string RawMouseTelemetry::format_device_handles() const {
    if (device_handle_count == 0u) return "none";
    std::string out;
    char buf[32];
    for (std::uint32_t i = 0; i < device_handle_count; ++i) {
        if (i > 0u) out.push_back(',');
        std::snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(device_handles[i]));
        out.append(buf);
    }
    return out;
}

void Win32RawMouseDecoder::reset() noexcept {
    has_last_abs = false;
    has_last_abs_time = false;
    last_abs_virtual_desktop = false;
    last_abs_device = 0;
    last_abs_x = 0.0f;
    last_abs_y = 0.0f;
    last_abs_time_us = 0;
}

void Win32RawMouseDecoder::reset_all() noexcept {
    reset();
    telemetry = RawMouseTelemetry{};
}

void Win32RawMouseDecoder::feed_raw_mouse(std::uintptr_t device_id, std::uint16_t us_flags, std::int32_t last_x,
                                          std::int32_t last_y, std::int32_t primary_w, std::int32_t primary_h,
                                          std::int32_t virtual_w, std::int32_t virtual_h, InputState& out,
                                          std::uint64_t now_us) noexcept {
    if ((us_flags & kFlagMoveAbsolute) != 0u) {
        ++telemetry.abs_packets;
        telemetry.record_device(device_id);
        // Ignore button/wheel/attribute-change absolute packets with (0, 0) coordinates so baseline and
        // idle gap timestamps stay intact.
        if (last_x == 0 && last_y == 0) return;
        const bool virt = (us_flags & kFlagVirtualDesktop) != 0u;
        const float sw = static_cast<float>(std::max<std::int32_t>(virt ? virtual_w : primary_w, 1));
        const float sh = static_cast<float>(std::max<std::int32_t>(virt ? virtual_h : primary_h, 1));
        const float px = static_cast<float>(last_x) * (sw / 65535.0f);
        const float py = static_cast<float>(last_y) * (sh / 65535.0f);
        const bool gap_exceeded = (now_us > 0u) && has_last_abs_time && (now_us >= last_abs_time_us) &&
                                  ((now_us - last_abs_time_us) >= kGapReseedUs);
        if (!has_last_abs || gap_exceeded || last_abs_virtual_desktop != virt || last_abs_device != device_id) {
            has_last_abs = true;
            last_abs_virtual_desktop = virt;
            last_abs_device = device_id;
            last_abs_x = px;
            last_abs_y = py;
            if (now_us > 0u) {
                last_abs_time_us = now_us;
                has_last_abs_time = true;
            } else {
                has_last_abs_time = false;
            }
            return;
        }
        out.raw_mouse_dx += (px - last_abs_x);
        out.raw_mouse_dy += (py - last_abs_y);
        last_abs_x = px;
        last_abs_y = py;
        if (now_us > 0u) {
            last_abs_time_us = now_us;
            has_last_abs_time = true;
        }
        return;
    }
    ++telemetry.rel_packets;
    telemetry.record_device(device_id);
    has_last_abs = false;
    has_last_abs_time = false;
    out.raw_mouse_dx += static_cast<float>(last_x);
    out.raw_mouse_dy += static_cast<float>(last_y);
}

void Platform::record_linux_rel_mouse_packet(std::uintptr_t device_id) noexcept {
    ++win32_raw_mouse_.telemetry.rel_packets;
    win32_raw_mouse_.telemetry.record_device(device_id);
}

void Platform::feed_win32_raw_mouse(std::uintptr_t device_id, std::uint16_t us_flags, std::int32_t last_x,
                                    std::int32_t last_y, std::int32_t primary_w, std::int32_t primary_h,
                                    std::int32_t virtual_w, std::int32_t virtual_h, std::uint64_t now_us) noexcept {
    win32_raw_mouse_.feed_raw_mouse(device_id, us_flags, last_x, last_y, primary_w, primary_h, virtual_w, virtual_h,
                                    input_, now_us);
}

void Platform::reset_win32_raw_mouse() noexcept {
    win32_raw_mouse_.reset();
}

#ifdef _WIN32
std::uint64_t Platform::unwrap_win32_msg_time_us(std::uint32_t msg_ms) noexcept {
    if (!has_last_win32_msg_time_) {
        has_last_win32_msg_time_ = true;
        last_win32_msg_time_ms_ = msg_ms;
        unwrapped_win32_msg_time_us_ = 1'000'000u;
        return unwrapped_win32_msg_time_us_;
    }
    const std::uint32_t delta_ms = msg_ms - last_win32_msg_time_ms_;
    if (delta_ms < 0x80000000u) {
        unwrapped_win32_msg_time_us_ += static_cast<std::uint64_t>(delta_ms) * 1000u;
        last_win32_msg_time_ms_ = msg_ms;
    }
    return unwrapped_win32_msg_time_us_;
}
#endif

#ifdef _WIN32
namespace {

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

void enable_windows_dpi_awareness() noexcept {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(void*);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn) {
            if (fn(reinterpret_cast<void*>(static_cast<std::intptr_t>(-4)))) return;
        }
    }
    SetProcessDPIAware();
}

float query_window_dpi_scale(HWND hwnd) noexcept {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using GetDpiFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn && hwnd) {
            const UINT dpi = fn(hwnd);
            if (dpi >= 48u && dpi <= 960u) {
                return static_cast<float>(dpi) / 96.0f;
            }
        }
    }
    return 1.0f;
}

LRESULT CALLBACK islwe_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self =
        reinterpret_cast<Platform*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); // NOLINT(performance-no-int-to-ptr)
    if (!self) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto& in = self->mutable_input();
    switch (msg) {
    case WM_CLOSE:
    case WM_DESTROY:
        in.quit_requested = true;
        PostQuitMessage(0);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(in.mouse_captured ? nullptr : LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_KILLFOCUS:
        in.keys.fill(false);
        in.lmb_down = in.rmb_down = in.mmb_down = false;
        self->set_mouse_capture(false);
        self->reset_win32_raw_mouse();
        in.raw_mouse_dx = 0.0f;
        in.raw_mouse_dy = 0.0f;
        return 0;
    case WM_SETFOCUS:
        self->reset_win32_raw_mouse();
        in.raw_mouse_dx = 0.0f;
        in.raw_mouse_dy = 0.0f;
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const int vk = map_win32_vk(static_cast<std::uint32_t>(wp));
        if (vk > 0 && vk < 256) {
            const auto idx = static_cast<std::size_t>(vk);
            if (!in.keys[idx]) in.keys_pressed[idx] = true;
            in.keys[idx] = true;
        }
        return (msg == WM_SYSKEYDOWN && wp == VK_F4) ? DefWindowProcW(hwnd, msg, wp, lp) : 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        const int vk = map_win32_vk(static_cast<std::uint32_t>(wp));
        if (vk > 0 && vk < 256) in.keys[static_cast<std::size_t>(vk)] = false;
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (!in.lmb_down) in.lmb_pressed = true;
        in.lmb_down = true;
        return 0;
    case WM_LBUTTONUP:
        in.lmb_down = false;
        return 0;
    case WM_RBUTTONDOWN:
        if (!in.rmb_down) in.rmb_pressed = true;
        in.rmb_down = true;
        return 0;
    case WM_RBUTTONUP:
        in.rmb_down = false;
        return 0;
    case WM_MBUTTONDOWN:
        if (!in.mmb_down) in.mmb_pressed = true;
        in.mmb_down = true;
        return 0;
    case WM_MBUTTONUP:
        in.mmb_down = false;
        return 0;
    case WM_MOUSEMOVE:
        in.mouse_x = static_cast<float>(static_cast<short>(LOWORD(lp)));
        in.mouse_y = static_cast<float>(static_cast<short>(HIWORD(lp)));
        return 0;
    case WM_INPUT: {
        // HID 0x01/0x02 raw mouse deltas (§15.6), handling both relative and MOUSE_MOVE_ABSOLUTE devices.
        UINT sz = 0;
        GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz,
                        sizeof(RAWINPUTHEADER)); // NOLINT(performance-no-int-to-ptr)
        if (sz > 0 && sz <= 256u) {
            alignas(RAWINPUT) std::uint8_t buf[256];
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) ==
                sz) { // NOLINT(performance-no-int-to-ptr)
                const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                if (raw->header.dwType == RIM_TYPEMOUSE) {
                    const std::uint64_t pkt_us =
                        self->unwrap_win32_msg_time_us(static_cast<std::uint32_t>(GetMessageTime()));
                    self->feed_win32_raw_mouse(
                        reinterpret_cast<std::uintptr_t>(raw->header.hDevice), raw->data.mouse.usFlags,
                        static_cast<std::int32_t>(raw->data.mouse.lLastX),
                        static_cast<std::int32_t>(raw->data.mouse.lLastY), GetSystemMetrics(SM_CXSCREEN),
                        GetSystemMetrics(SM_CYSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN),
                        GetSystemMetrics(SM_CYVIRTUALSCREEN), pkt_us);
                }
            }
        }
        return 0;
    }
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace
#else
namespace {

struct LinuxPlatformState {
    Platform* owner{nullptr};
    bool has_last_mouse{false};
    float last_mouse_x{0.0f};
    float last_mouse_y{0.0f};

    int pad_fd{-1};
    bool pad_is_evdev{false};
    std::uint32_t pad_probe_counter{0};
    LinuxGamepadDecoder pad_decoder{};

#ifdef ISLWE_HAS_XCB
    xcb_connection_t* xcb_conn{nullptr};
    xcb_window_t xcb_win{0};
    xcb_window_t xcb_root{0};
    xcb_atom_t wm_protocols_atom{0};
    xcb_atom_t wm_delete_atom{0};
    xcb_atom_t net_wm_name_atom{0};
    xcb_atom_t utf8_string_atom{0};
    xcb_atom_t net_wm_state_atom{0};
    xcb_atom_t net_wm_state_fullscreen_atom{0};
    std::array<std::uint32_t, 256> xcb_keysyms{};
#endif

#ifdef ISLWE_HAS_WAYLAND
    wl_display* wl_disp{nullptr};
    wl_registry* wl_reg{nullptr};
    wl_compositor* wl_comp{nullptr};
    wl_surface* wl_surf{nullptr};
    xdg_wm_base* wl_wm_base{nullptr};
    xdg_surface* wl_xdg_surf{nullptr};
    xdg_toplevel* wl_toplevel{nullptr};
    wl_seat* wl_seat_obj{nullptr};
    wl_keyboard* wl_kb{nullptr};
    wl_pointer* wl_ptr{nullptr};
    std::uint32_t wl_ptr_enter_serial{0};
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
    zwp_pointer_constraints_v1* wl_ptr_constraints{nullptr};
    zwp_relative_pointer_manager_v1* wl_rel_ptr_mgr{nullptr};
    zwp_locked_pointer_v1* wl_locked_ptr{nullptr};
    zwp_relative_pointer_v1* wl_rel_ptr{nullptr};
#endif
    bool wl_configured{false};
    std::uint32_t wl_configured_w{0};
    std::uint32_t wl_configured_h{0};
#endif
};

#ifdef ISLWE_HAS_WAYLAND
void wl_kb_keymap(void*, wl_keyboard*, std::uint32_t, int fd, std::uint32_t) {
    if (fd >= 0) close(fd);
}
void wl_kb_enter(void*, wl_keyboard*, std::uint32_t, wl_surface*, wl_array*) {}
void wl_kb_leave(void* data, wl_keyboard*, std::uint32_t, wl_surface*) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (st && st->owner) st->owner->mutable_input().keys.fill(false);
}
void wl_kb_key(void* data, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t key, std::uint32_t state) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    const int vk = map_evdev_key_to_vk(key);
    if (vk <= 0 || vk >= 256) return;
    auto& in = st->owner->mutable_input();
    const bool down = (state == WL_KEYBOARD_KEY_STATE_PRESSED);
    if (down && !in.keys[static_cast<std::size_t>(vk)]) {
        in.keys_pressed[static_cast<std::size_t>(vk)] = true;
    }
    in.keys[static_cast<std::size_t>(vk)] = down;
}
void wl_kb_modifiers(void*, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {}
void wl_kb_repeat_info(void*, wl_keyboard*, std::int32_t, std::int32_t) {}

const wl_keyboard_listener& get_wl_keyboard_listener() noexcept {
    static const wl_keyboard_listener l = [] {
        wl_keyboard_listener v{};
        v.keymap = wl_kb_keymap;
        v.enter = wl_kb_enter;
        v.leave = wl_kb_leave;
        v.key = wl_kb_key;
        v.modifiers = wl_kb_modifiers;
        v.repeat_info = wl_kb_repeat_info;
        return v;
    }();
    return l;
}

void wl_ptr_enter(void* data, wl_pointer* ptr, std::uint32_t serial, wl_surface*, wl_fixed_t sx, wl_fixed_t sy) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    st->wl_ptr_enter_serial = serial;
    const float mx = static_cast<float>(wl_fixed_to_double(sx));
    const float my = static_cast<float>(wl_fixed_to_double(sy));
    st->last_mouse_x = mx;
    st->last_mouse_y = my;
    st->has_last_mouse = true;
    st->owner->mutable_input().mouse_x = mx;
    st->owner->mutable_input().mouse_y = my;
    if (st->owner->input().mouse_captured && ptr) {
        wl_pointer_set_cursor(ptr, serial, nullptr, 0, 0);
    }
}
void wl_ptr_leave(void* data, wl_pointer*, std::uint32_t, wl_surface*) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (st) st->has_last_mouse = false;
}
void wl_ptr_motion(void* data, wl_pointer*, std::uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    const float mx = static_cast<float>(wl_fixed_to_double(sx));
    const float my = static_cast<float>(wl_fixed_to_double(sy));
    auto& in = st->owner->mutable_input();
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
    if (!st->wl_rel_ptr && st->has_last_mouse) {
        in.raw_mouse_dx += (mx - st->last_mouse_x);
        in.raw_mouse_dy += (my - st->last_mouse_y);
        st->owner->record_linux_rel_mouse_packet(1u);
    }
#else
    if (st->has_last_mouse) {
        in.raw_mouse_dx += (mx - st->last_mouse_x);
        in.raw_mouse_dy += (my - st->last_mouse_y);
        st->owner->record_linux_rel_mouse_packet(1u);
    }
#endif
    st->last_mouse_x = mx;
    st->last_mouse_y = my;
    st->has_last_mouse = true;
    in.mouse_x = mx;
    in.mouse_y = my;
}
void wl_ptr_button(void* data, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button, std::uint32_t state) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    auto& in = st->owner->mutable_input();
    const bool down = (state == WL_POINTER_BUTTON_STATE_PRESSED);
    if (button == 0x110u) { // BTN_LEFT
        if (down && !in.lmb_down) in.lmb_pressed = true;
        in.lmb_down = down;
    } else if (button == 0x111u) { // BTN_RIGHT
        if (down && !in.rmb_down) in.rmb_pressed = true;
        in.rmb_down = down;
    } else if (button == 0x112u) { // BTN_MIDDLE
        if (down && !in.mmb_down) in.mmb_pressed = true;
        in.mmb_down = down;
    }
}

#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
void wl_rel_ptr_motion(void* data, zwp_relative_pointer_v1*, std::uint32_t, std::uint32_t, wl_fixed_t dx, wl_fixed_t dy,
                       wl_fixed_t dx_unaccel, wl_fixed_t dy_unaccel) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    auto& in = st->owner->mutable_input();
    const double rx = wl_fixed_to_double(dx_unaccel != 0 ? dx_unaccel : dx);
    const double ry = wl_fixed_to_double(dy_unaccel != 0 ? dy_unaccel : dy);
    in.raw_mouse_dx += static_cast<float>(rx);
    in.raw_mouse_dy += static_cast<float>(ry);
    st->owner->record_linux_rel_mouse_packet(1u);
}

const zwp_relative_pointer_v1_listener& get_wl_rel_ptr_listener() noexcept {
    static const zwp_relative_pointer_v1_listener l = [] {
        zwp_relative_pointer_v1_listener v{};
        v.relative_motion = wl_rel_ptr_motion;
        return v;
    }();
    return l;
}
#endif
void wl_ptr_axis(void*, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t) {}
void wl_ptr_frame(void*, wl_pointer*) {}
void wl_ptr_axis_source(void*, wl_pointer*, std::uint32_t) {}
void wl_ptr_axis_stop(void*, wl_pointer*, std::uint32_t, std::uint32_t) {}
void wl_ptr_axis_discrete(void*, wl_pointer*, std::uint32_t, std::int32_t) {}

const wl_pointer_listener& get_wl_pointer_listener() noexcept {
    static const wl_pointer_listener l = [] {
        wl_pointer_listener v{};
        v.enter = wl_ptr_enter;
        v.leave = wl_ptr_leave;
        v.motion = wl_ptr_motion;
        v.button = wl_ptr_button;
        v.axis = wl_ptr_axis;
        v.frame = wl_ptr_frame;
        v.axis_source = wl_ptr_axis_source;
        v.axis_stop = wl_ptr_axis_stop;
        v.axis_discrete = wl_ptr_axis_discrete;
        return v;
    }();
    return l;
}

void wl_seat_capabilities(void* data, wl_seat* seat, std::uint32_t caps) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st) return;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0u && !st->wl_kb) {
        st->wl_kb = wl_seat_get_keyboard(seat);
        if (st->wl_kb) wl_keyboard_add_listener(st->wl_kb, &get_wl_keyboard_listener(), st);
    } else if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) == 0u && st->wl_kb) {
        wl_keyboard_destroy(st->wl_kb);
        st->wl_kb = nullptr;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) != 0u && !st->wl_ptr) {
        st->wl_ptr = wl_seat_get_pointer(seat);
        if (st->wl_ptr) wl_pointer_add_listener(st->wl_ptr, &get_wl_pointer_listener(), st);
    } else if ((caps & WL_SEAT_CAPABILITY_POINTER) == 0u && st->wl_ptr) {
        wl_pointer_destroy(st->wl_ptr);
        st->wl_ptr = nullptr;
    }
}
void wl_seat_name(void*, wl_seat*, const char*) {}

const wl_seat_listener& get_wl_seat_listener() noexcept {
    static const wl_seat_listener l = [] {
        wl_seat_listener v{};
        v.capabilities = wl_seat_capabilities;
        v.name = wl_seat_name;
        return v;
    }();
    return l;
}

void wl_wm_base_ping(void*, xdg_wm_base* base, std::uint32_t serial) {
    xdg_wm_base_pong(base, serial);
}

const xdg_wm_base_listener& get_xdg_wm_base_listener() noexcept {
    static const xdg_wm_base_listener l = [] {
        xdg_wm_base_listener v{};
        v.ping = wl_wm_base_ping;
        return v;
    }();
    return l;
}

void wl_xdg_surface_configure(void* data, xdg_surface* xsurf, std::uint32_t serial) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    xdg_surface_ack_configure(xsurf, serial);
    if (st) st->wl_configured = true;
}

const xdg_surface_listener& get_xdg_surface_listener() noexcept {
    static const xdg_surface_listener l = [] {
        xdg_surface_listener v{};
        v.configure = wl_xdg_surface_configure;
        return v;
    }();
    return l;
}

void wl_xdg_toplevel_configure(void* data, xdg_toplevel*, std::int32_t width, std::int32_t height, wl_array*) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (st && width >= 64 && height >= 64) {
        st->wl_configured_w = static_cast<std::uint32_t>(width);
        st->wl_configured_h = static_cast<std::uint32_t>(height);
    }
}
void wl_xdg_toplevel_close(void* data, xdg_toplevel*) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (st && st->owner) st->owner->mutable_input().quit_requested = true;
}

const xdg_toplevel_listener& get_xdg_toplevel_listener() noexcept {
    static const xdg_toplevel_listener l = [] {
        xdg_toplevel_listener v{};
        v.configure = wl_xdg_toplevel_configure;
        v.close = wl_xdg_toplevel_close;
        return v;
    }();
    return l;
}

void wl_reg_global(void* data, wl_registry* reg, std::uint32_t name, const char* iface, std::uint32_t version) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !iface) return;
    if (std::strcmp(iface, wl_compositor_interface.name) == 0 && !st->wl_comp) {
        st->wl_comp = static_cast<wl_compositor*>(
            wl_registry_bind(reg, name, &wl_compositor_interface, std::min<std::uint32_t>(version, 4u)));
    } else if (std::strcmp(iface, xdg_wm_base_interface.name) == 0 && !st->wl_wm_base) {
        st->wl_wm_base = static_cast<xdg_wm_base*>(
            wl_registry_bind(reg, name, &xdg_wm_base_interface, std::min<std::uint32_t>(version, 2u)));
        if (st->wl_wm_base) xdg_wm_base_add_listener(st->wl_wm_base, &get_xdg_wm_base_listener(), st);
    } else if (std::strcmp(iface, wl_seat_interface.name) == 0 && !st->wl_seat_obj) {
        st->wl_seat_obj = static_cast<wl_seat*>(
            wl_registry_bind(reg, name, &wl_seat_interface, std::min<std::uint32_t>(version, 5u)));
        if (st->wl_seat_obj) wl_seat_add_listener(st->wl_seat_obj, &get_wl_seat_listener(), st);
    }
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
    else if (std::strcmp(iface, zwp_pointer_constraints_v1_interface.name) == 0 && !st->wl_ptr_constraints) {
        st->wl_ptr_constraints = static_cast<zwp_pointer_constraints_v1*>(
            wl_registry_bind(reg, name, &zwp_pointer_constraints_v1_interface, 1u));
    } else if (std::strcmp(iface, zwp_relative_pointer_manager_v1_interface.name) == 0 && !st->wl_rel_ptr_mgr) {
        st->wl_rel_ptr_mgr = static_cast<zwp_relative_pointer_manager_v1*>(
            wl_registry_bind(reg, name, &zwp_relative_pointer_manager_v1_interface, 1u));
    }
#endif
}
void wl_reg_global_remove(void*, wl_registry*, std::uint32_t) {}

const wl_registry_listener& get_wl_registry_listener() noexcept {
    static const wl_registry_listener l = [] {
        wl_registry_listener v{};
        v.global = wl_reg_global;
        v.global_remove = wl_reg_global_remove;
        return v;
    }();
    return l;
}

void cleanup_wayland_state(LinuxPlatformState* st) {
    if (!st) return;
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
    if (st->wl_rel_ptr) {
        zwp_relative_pointer_v1_destroy(st->wl_rel_ptr);
        st->wl_rel_ptr = nullptr;
    }
    if (st->wl_locked_ptr) {
        zwp_locked_pointer_v1_destroy(st->wl_locked_ptr);
        st->wl_locked_ptr = nullptr;
    }
    if (st->wl_rel_ptr_mgr) {
        zwp_relative_pointer_manager_v1_destroy(st->wl_rel_ptr_mgr);
        st->wl_rel_ptr_mgr = nullptr;
    }
    if (st->wl_ptr_constraints) {
        zwp_pointer_constraints_v1_destroy(st->wl_ptr_constraints);
        st->wl_ptr_constraints = nullptr;
    }
#endif
    if (st->wl_ptr) {
        wl_pointer_destroy(st->wl_ptr);
        st->wl_ptr = nullptr;
    }
    if (st->wl_kb) {
        wl_keyboard_destroy(st->wl_kb);
        st->wl_kb = nullptr;
    }
    if (st->wl_seat_obj) {
        wl_seat_destroy(st->wl_seat_obj);
        st->wl_seat_obj = nullptr;
    }
    if (st->wl_toplevel) {
        xdg_toplevel_destroy(st->wl_toplevel);
        st->wl_toplevel = nullptr;
    }
    if (st->wl_xdg_surf) {
        xdg_surface_destroy(st->wl_xdg_surf);
        st->wl_xdg_surf = nullptr;
    }
    if (st->wl_surf) {
        wl_surface_destroy(st->wl_surf);
        st->wl_surf = nullptr;
    }
    if (st->wl_wm_base) {
        xdg_wm_base_destroy(st->wl_wm_base);
        st->wl_wm_base = nullptr;
    }
    if (st->wl_comp) {
        wl_compositor_destroy(st->wl_comp);
        st->wl_comp = nullptr;
    }
    if (st->wl_reg) {
        wl_registry_destroy(st->wl_reg);
        st->wl_reg = nullptr;
    }
    if (st->wl_disp) {
        wl_display_disconnect(st->wl_disp);
        st->wl_disp = nullptr;
    }
    st->wl_configured = false;
}
#endif

#ifdef ISLWE_HAS_XCB
xcb_atom_t intern_xcb_atom(xcb_connection_t* conn, std::string_view name) {
    const auto ck = xcb_intern_atom(conn, 0, static_cast<std::uint16_t>(name.size()), name.data());
    xcb_intern_atom_reply_t* rep = xcb_intern_atom_reply(conn, ck, nullptr);
    if (!rep) return 0;
    const xcb_atom_t atom = rep->atom;
    std::free(rep);
    return atom;
}
#endif

} // namespace
#endif

Platform::~Platform() {
    shutdown();
}

bool Platform::init(const WindowConfig& cfg) {
    shutdown();
    width_ = cfg.width;
    height_ = cfg.height;
    input_ = InputState{};
    win32_raw_mouse_.reset_all();
#ifdef _WIN32
    has_last_win32_msg_time_ = false;
    last_win32_msg_time_ms_ = 0;
    unwrapped_win32_msg_time_us_ = 0;
#endif
    handle_ = NativeWindowHandle{};

    if (!cfg.video) {
        has_window_ = false;
        return true;
    }

#ifdef _WIN32
    enable_windows_dpi_awareness();
    HINSTANCE hinst = GetModuleHandleW(nullptr);
    static constexpr wchar_t kClassName[] = L"ISLWE_NATIVE_WINDOW_V2";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = islwe_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!cfg.resizable) {
        style &= ~static_cast<DWORD>(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }
    RECT rc{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    AdjustWindowRect(&rc, style, FALSE);

    const std::wstring wtitle = utf8_to_wide(cfg.title);
    HWND hwnd = CreateWindowExW(0, kClassName, wtitle.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                                rc.bottom - rc.top, nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return false;

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    dpi_scale_ = query_window_dpi_scale(hwnd);
    windowed_style_ = static_cast<std::uint32_t>(style);
    RECT wr{};
    if (GetWindowRect(hwnd, &wr)) {
        windowed_x_ = wr.left;
        windowed_y_ = wr.top;
        windowed_w_ = wr.right - wr.left;
        windowed_h_ = wr.bottom - wr.top;
    }

    // Register HID raw mouse input (UsagePage 0x01, Usage 0x02) (§15.6)
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = 0;
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    RECT cr{};
    if (GetClientRect(hwnd, &cr) && cr.right > cr.left && cr.bottom > cr.top) {
        width_ = static_cast<std::uint32_t>(cr.right - cr.left);
        height_ = static_cast<std::uint32_t>(cr.bottom - cr.top);
    }

    handle_.backend = WindowBackend::Win32;
    handle_.native_window = hwnd;
    handle_.native_instance = hinst;
    has_window_ = true;
    return true;
#else
    auto* st = new LinuxPlatformState();
    st->owner = this;
    linux_state_ = st;

    const char* forced_be = std::getenv("ISLWE_PLATFORM_BACKEND");
    const bool force_xcb = (forced_be && std::strcmp(forced_be, "xcb") == 0);
    const bool force_wl = (forced_be && std::strcmp(forced_be, "wayland") == 0);
    const bool try_wl = force_wl || (!force_xcb && std::getenv("WAYLAND_DISPLAY") != nullptr);

#ifdef ISLWE_HAS_WAYLAND
    if (try_wl) {
        st->wl_disp = wl_display_connect(nullptr);
        if (st->wl_disp) {
            st->wl_reg = wl_display_get_registry(st->wl_disp);
            if (st->wl_reg) {
                wl_registry_add_listener(st->wl_reg, &get_wl_registry_listener(), st);
                wl_display_roundtrip(st->wl_disp);
                wl_display_roundtrip(st->wl_disp);
            }
            if (st->wl_comp && st->wl_wm_base) {
                st->wl_surf = wl_compositor_create_surface(st->wl_comp);
                if (st->wl_surf) {
                    st->wl_xdg_surf = xdg_wm_base_get_xdg_surface(st->wl_wm_base, st->wl_surf);
                }
                if (st->wl_xdg_surf) {
                    xdg_surface_add_listener(st->wl_xdg_surf, &get_xdg_surface_listener(), st);
                    st->wl_toplevel = xdg_surface_get_toplevel(st->wl_xdg_surf);
                }
                if (st->wl_toplevel) {
                    xdg_toplevel_add_listener(st->wl_toplevel, &get_xdg_toplevel_listener(), st);
                    const std::string tstr(cfg.title);
                    xdg_toplevel_set_title(st->wl_toplevel, tstr.c_str());
                    xdg_toplevel_set_app_id(st->wl_toplevel, "islwe");
                    wl_surface_commit(st->wl_surf);
                    for (int tries = 0; tries < 64 && !st->wl_configured; ++tries) {
                        if (wl_display_roundtrip(st->wl_disp) < 0) break;
                    }
                    if (st->wl_configured) {
                        if (st->wl_configured_w >= 64u && st->wl_configured_h >= 64u) {
                            width_ = st->wl_configured_w;
                            height_ = st->wl_configured_h;
                        }
                        handle_.backend = WindowBackend::Wayland;
                        handle_.native_instance = st->wl_disp;
                        handle_.native_window = st->wl_surf;
                        has_window_ = true;
                        return true;
                    }
                }
            }
            cleanup_wayland_state(st);
        }
    }
#else
    (void)try_wl;
#endif

#ifdef ISLWE_HAS_XCB
    if (!force_wl) {
        int screen_num = 0;
        st->xcb_conn = xcb_connect(nullptr, &screen_num);
        if (st->xcb_conn && xcb_connection_has_error(st->xcb_conn) == 0) {
            const xcb_setup_t* setup = xcb_get_setup(st->xcb_conn);
            xcb_screen_iterator_t iter = xcb_setup_roots_iterator(setup);
            for (int i = 0; i < screen_num && iter.rem > 0; ++i) {
                xcb_screen_next(&iter);
            }
            xcb_screen_t* screen = iter.data;
            if (screen) {
                st->xcb_win = xcb_generate_id(st->xcb_conn);
                const std::uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
                const std::uint32_t values[2] = {screen->black_pixel,
                                                 XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY |
                                                     XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE |
                                                     XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE |
                                                     XCB_EVENT_MASK_POINTER_MOTION};
                xcb_create_window(st->xcb_conn, XCB_COPY_FROM_PARENT, st->xcb_win, screen->root, 0, 0,
                                  static_cast<std::uint16_t>(width_), static_cast<std::uint16_t>(height_), 0,
                                  XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, mask, values);

                st->xcb_root = screen->root;
                st->wm_protocols_atom = intern_xcb_atom(st->xcb_conn, "WM_PROTOCOLS");
                st->wm_delete_atom = intern_xcb_atom(st->xcb_conn, "WM_DELETE_WINDOW");
                st->net_wm_name_atom = intern_xcb_atom(st->xcb_conn, "_NET_WM_NAME");
                st->utf8_string_atom = intern_xcb_atom(st->xcb_conn, "UTF8_STRING");
                st->net_wm_state_atom = intern_xcb_atom(st->xcb_conn, "_NET_WM_STATE");
                st->net_wm_state_fullscreen_atom = intern_xcb_atom(st->xcb_conn, "_NET_WM_STATE_FULLSCREEN");

                if (st->wm_protocols_atom != 0 && st->wm_delete_atom != 0) {
                    xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win, st->wm_protocols_atom,
                                        XCB_ATOM_ATOM, 32, 1, &st->wm_delete_atom);
                }

                // Query core X11 keyboard mapping table (zero extra keysyms library needed)
                const xcb_keycode_t min_kc = setup->min_keycode;
                const xcb_keycode_t max_kc = setup->max_keycode;
                if (max_kc >= min_kc) {
                    const std::uint8_t kc_count = static_cast<std::uint8_t>(max_kc - min_kc + 1u);
                    const auto km_ck = xcb_get_keyboard_mapping(st->xcb_conn, min_kc, kc_count);
                    if (xcb_get_keyboard_mapping_reply_t* km_rep =
                            xcb_get_keyboard_mapping_reply(st->xcb_conn, km_ck, nullptr)) {
                        const xcb_keysym_t* syms = xcb_get_keyboard_mapping_keysyms(km_rep);
                        const int per_kc = km_rep->keysyms_per_keycode;
                        if (syms && per_kc > 0) {
                            for (std::uint32_t k = min_kc; k <= max_kc; ++k) {
                                st->xcb_keysyms[k] = syms[(k - min_kc) * static_cast<std::uint32_t>(per_kc)];
                            }
                        }
                        std::free(km_rep);
                    }
                }

                handle_.backend = WindowBackend::Xcb;
                handle_.native_instance = st->xcb_conn;
                handle_.xcb_window_id = st->xcb_win;
                has_window_ = true;
                set_title(cfg.title);
                xcb_map_window(st->xcb_conn, st->xcb_win);
                xcb_flush(st->xcb_conn);
                return true;
            }
            xcb_disconnect(st->xcb_conn);
            st->xcb_conn = nullptr;
        } else if (st->xcb_conn) {
            xcb_disconnect(st->xcb_conn);
            st->xcb_conn = nullptr;
        }
    }
#endif

    shutdown();
    return false;
#endif
}

void Platform::shutdown() {
    if (input_.mouse_captured) {
        set_mouse_capture(false);
    }
#ifdef _WIN32
    if (handle_.native_window) {
        DestroyWindow(static_cast<HWND>(handle_.native_window));
        handle_.native_window = nullptr;
    }
#else
    if (linux_state_) {
        auto* st = static_cast<LinuxPlatformState*>(linux_state_);
        if (st->pad_fd >= 0) {
            close(st->pad_fd);
            st->pad_fd = -1;
        }
#ifdef ISLWE_HAS_WAYLAND
        cleanup_wayland_state(st);
#endif
#ifdef ISLWE_HAS_XCB
        if (st->xcb_conn) {
            if (st->xcb_win != 0) {
                xcb_destroy_window(st->xcb_conn, st->xcb_win);
                xcb_flush(st->xcb_conn);
            }
            xcb_disconnect(st->xcb_conn);
        }
#endif
        delete st;
        linux_state_ = nullptr;
    }
#endif
    handle_ = NativeWindowHandle{};
    win32_raw_mouse_.reset();
    has_window_ = false;
}

void Platform::poll_events() {
    input_.keys_pressed.fill(false);
    input_.lmb_pressed = false;
    input_.rmb_pressed = false;
    input_.mmb_pressed = false;
    input_.raw_mouse_dx = 0.0f;
    input_.raw_mouse_dy = 0.0f;

#ifdef _WIN32
    if (has_window_) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                input_.quit_requested = true;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        RECT rc{};
        if (GetClientRect(static_cast<HWND>(handle_.native_window), &rc)) {
            if (rc.right > rc.left && rc.bottom > rc.top) {
                width_ = static_cast<std::uint32_t>(rc.right - rc.left);
                height_ = static_cast<std::uint32_t>(rc.bottom - rc.top);
            }
        }
        dpi_scale_ = query_window_dpi_scale(static_cast<HWND>(handle_.native_window));
    }

    // Poll XInput controller 0: thumbsticks, face/shoulder buttons & analog triggers through shared GamepadButtonMap
    // (§15.6.1, AP7-A3)
    XINPUT_STATE xst{};
    if (XInputGetState(0, &xst) == ERROR_SUCCESS) {
        decode_xinput_gamepad_state(xst.Gamepad.wButtons, xst.Gamepad.bLeftTrigger, xst.Gamepad.bRightTrigger,
                                    xst.Gamepad.sThumbLX, xst.Gamepad.sThumbLY, xst.Gamepad.sThumbRX,
                                    xst.Gamepad.sThumbRY, pad_button_map_, input_);
    } else {
        input_.pad_connected = false;
        input_.pad_lx = input_.pad_ly = input_.pad_rx = input_.pad_ry = input_.pad_lt = input_.pad_rt = 0.0f;
        for (std::size_t vk = 1; vk < 256u; ++vk) {
            if (input_.pad_keys_down[vk]) {
                apply_pad_vk_button(input_, static_cast<int>(vk), false);
                input_.pad_keys_down[vk] = false;
            }
        }
    }
#else
    if (!linux_state_) return;
    auto* st = static_cast<LinuxPlatformState*>(linux_state_);

#ifdef ISLWE_HAS_WAYLAND
    if (handle_.backend == WindowBackend::Wayland && st->wl_disp) {
        while (wl_display_prepare_read(st->wl_disp) != 0) {
            if (wl_display_dispatch_pending(st->wl_disp) < 0) {
                input_.quit_requested = true;
                break;
            }
        }
        if (wl_display_flush(st->wl_disp) < 0) {
            wl_display_cancel_read(st->wl_disp);
        } else {
            pollfd pfd{};
            pfd.fd = wl_display_get_fd(st->wl_disp);
            pfd.events = POLLIN;
            if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN) != 0) {
                (void)wl_display_read_events(st->wl_disp);
            } else {
                wl_display_cancel_read(st->wl_disp);
            }
        }
        if (wl_display_dispatch_pending(st->wl_disp) < 0) {
            input_.quit_requested = true;
        }
        if (st->wl_configured_w >= 64u && st->wl_configured_h >= 64u) {
            width_ = st->wl_configured_w;
            height_ = st->wl_configured_h;
        }
    }
#endif

#ifdef ISLWE_HAS_XCB
    if (handle_.backend == WindowBackend::Xcb && st->xcb_conn) {
        while (xcb_generic_event_t* ev = xcb_poll_for_event(st->xcb_conn)) {
            const std::uint8_t rt = static_cast<std::uint8_t>(ev->response_type & 0x7fu);
            switch (rt) {
            case XCB_KEY_PRESS:
            case XCB_KEY_RELEASE: {
                const auto* kev = reinterpret_cast<const xcb_key_press_event_t*>(ev);
                int vk = map_x11_keysym_to_vk(st->xcb_keysyms[kev->detail]);
                if (vk == 0 && kev->detail >= 8u) {
                    vk = map_evdev_key_to_vk(static_cast<std::uint32_t>(kev->detail - 8u));
                }
                if (vk > 0 && vk < 256) {
                    const bool down = (rt == XCB_KEY_PRESS);
                    if (down && !input_.keys[static_cast<std::size_t>(vk)]) {
                        input_.keys_pressed[static_cast<std::size_t>(vk)] = true;
                    }
                    input_.keys[static_cast<std::size_t>(vk)] = down;
                }
                break;
            }
            case XCB_BUTTON_PRESS:
            case XCB_BUTTON_RELEASE: {
                const auto* bev = reinterpret_cast<const xcb_button_press_event_t*>(ev);
                const bool down = (rt == XCB_BUTTON_PRESS);
                if (bev->detail == 1u) {
                    if (down && !input_.lmb_down) input_.lmb_pressed = true;
                    input_.lmb_down = down;
                } else if (bev->detail == 2u) {
                    if (down && !input_.mmb_down) input_.mmb_pressed = true;
                    input_.mmb_down = down;
                } else if (bev->detail == 3u) {
                    if (down && !input_.rmb_down) input_.rmb_pressed = true;
                    input_.rmb_down = down;
                }
                break;
            }
            case XCB_MOTION_NOTIFY: {
                const auto* mev = reinterpret_cast<const xcb_motion_notify_event_t*>(ev);
                const float mx = static_cast<float>(mev->event_x);
                const float my = static_cast<float>(mev->event_y);
                if (st->has_last_mouse) {
                    input_.raw_mouse_dx += (mx - st->last_mouse_x);
                    input_.raw_mouse_dy += (my - st->last_mouse_y);
                    record_linux_rel_mouse_packet(1u);
                }
                st->last_mouse_x = mx;
                st->last_mouse_y = my;
                st->has_last_mouse = true;
                input_.mouse_x = mx;
                input_.mouse_y = my;
                if (input_.mouse_captured && width_ > 64u && height_ > 64u) {
                    const float cx = static_cast<float>(width_) * 0.5f;
                    const float cy = static_cast<float>(height_) * 0.5f;
                    if (std::fabs(mx - cx) > static_cast<float>(width_) * 0.25f ||
                        std::fabs(my - cy) > static_cast<float>(height_) * 0.25f) {
                        xcb_warp_pointer(st->xcb_conn, XCB_NONE, st->xcb_win, 0, 0, 0, 0, static_cast<std::int16_t>(cx),
                                         static_cast<std::int16_t>(cy));
                        xcb_flush(st->xcb_conn);
                        st->last_mouse_x = cx;
                        st->last_mouse_y = cy;
                    }
                }
                break;
            }
            case XCB_CONFIGURE_NOTIFY: {
                const auto* cev = reinterpret_cast<const xcb_configure_notify_event_t*>(ev);
                if (cev->width > 0 && cev->height > 0) {
                    width_ = cev->width;
                    height_ = cev->height;
                }
                break;
            }
            case XCB_CLIENT_MESSAGE: {
                const auto* cme = reinterpret_cast<const xcb_client_message_event_t*>(ev);
                if (st->wm_delete_atom != 0 && cme->data.data32[0] == st->wm_delete_atom) {
                    input_.quit_requested = true;
                }
                break;
            }
            case XCB_DESTROY_NOTIFY:
                input_.quit_requested = true;
                break;
            default:
                break;
            }
            std::free(ev);
        }
    }
#endif

#if defined(ISLWE_HAS_LINUX_EVDEV) || defined(ISLWE_HAS_LINUX_JOYSTICK)
    struct FdGamepadReader final : GamepadEventReader {
        int fd{-1};
        std::ptrdiff_t read_bytes(void* dst, std::size_t cap) override {
            if (fd < 0) return 0;
            return static_cast<std::ptrdiff_t>(read(fd, dst, cap));
        }
    };

    if (st->pad_fd < 0 && (st->pad_probe_counter++ % 120u) == 0u) {
#ifdef ISLWE_HAS_LINUX_EVDEV
        // Prefer modern Linux evdev (/dev/input/event*) when a device advertises gamepad keys and axes
        for (int idx = 0; idx < 16 && st->pad_fd < 0; ++idx) {
            char dev_path[32];
            std::snprintf(dev_path, sizeof(dev_path), "/dev/input/event%d", idx);
            const int fd = open(dev_path, O_RDONLY | O_NONBLOCK);
            if (fd < 0) continue;
            unsigned long ev_bits[2]{};
            unsigned long key_bits[(KEY_MAX / (sizeof(unsigned long) * 8u)) + 2u]{};
            auto test_bit = [](const unsigned long* bits, unsigned bit) -> bool {
                const unsigned w = bit / (static_cast<unsigned>(sizeof(unsigned long)) * 8u);
                const unsigned b = bit % (static_cast<unsigned>(sizeof(unsigned long)) * 8u);
                return ((bits[w] >> b) & 1ul) != 0ul;
            };
            bool is_pad = false;
            if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) >= 0 && test_bit(ev_bits, EV_ABS) &&
                test_bit(ev_bits, EV_KEY) && ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) >= 0 &&
                (test_bit(key_bits, BTN_GAMEPAD) || test_bit(key_bits, BTN_SOUTH))) {
                is_pad = true;
            }
            if (is_pad) {
                st->pad_decoder.reset();
                st->pad_decoder.set_button_map(pad_button_map_);
                for (std::uint16_t abs_code :
                     {LinuxGamepadDecoder::kAbsX, LinuxGamepadDecoder::kAbsY, LinuxGamepadDecoder::kAbsZ,
                      LinuxGamepadDecoder::kAbsRx, LinuxGamepadDecoder::kAbsRy, LinuxGamepadDecoder::kAbsRz}) {
                    input_absinfo ai{};
                    if (ioctl(fd, EVIOCGABS(abs_code), &ai) >= 0 && ai.maximum > ai.minimum) {
                        st->pad_decoder.set_evdev_axis_range(abs_code, ai.minimum, ai.maximum);
                    }
                }
                st->pad_fd = fd;
                st->pad_is_evdev = true;
            } else {
                close(fd);
            }
        }
#endif
#ifdef ISLWE_HAS_LINUX_JOYSTICK
        if (st->pad_fd < 0) {
            for (int idx = 0; idx < 4 && st->pad_fd < 0; ++idx) {
                char js_path[32];
                std::snprintf(js_path, sizeof(js_path), "/dev/input/js%d", idx);
                const int fd = open(js_path, O_RDONLY | O_NONBLOCK);
                if (fd < 0) continue;
                std::uint8_t num_axes = 0u;
                std::uint8_t num_buttons = 0u;
                std::array<std::uint16_t, static_cast<std::size_t>(KEY_MAX - BTN_MISC + 1)> btn_map{};
                bool is_pad = false;
                if (ioctl(fd, JSIOCGAXES, &num_axes) >= 0 && ioctl(fd, JSIOCGBUTTONS, &num_buttons) >= 0 &&
                    ioctl(fd, JSIOCGBTNMAP, btn_map.data()) >= 0) {
                    is_pad = is_linux_js_gamepad_device(num_axes, num_buttons, btn_map.data(), btn_map.size());
                }
                if (is_pad) {
                    st->pad_decoder.reset();
                    st->pad_decoder.set_button_map(pad_button_map_);
                    st->pad_fd = fd;
                    st->pad_is_evdev = false;
                } else {
                    close(fd);
                }
            }
        }
#endif
    }

    if (st->pad_fd >= 0) {
        FdGamepadReader reader{};
        reader.fd = st->pad_fd;
        const bool alive =
            st->pad_is_evdev ? st->pad_decoder.poll_evdev(reader, input_) : st->pad_decoder.poll_js(reader, input_);
        if (!alive) {
            close(st->pad_fd);
            st->pad_fd = -1;
            st->pad_is_evdev = false;
            st->pad_decoder.reset();
            input_.pad_connected = false;
            input_.pad_lx = input_.pad_ly = input_.pad_rx = input_.pad_ry = 0.0f;
        }
    }
#endif
#endif
}

void Platform::set_mouse_capture(bool capture) {
    const bool was_captured = input_.mouse_captured;
    input_.mouse_captured = capture;
    win32_raw_mouse_.reset();
    input_.raw_mouse_dx = 0.0f;
    input_.raw_mouse_dy = 0.0f;
#ifdef _WIN32
    if (!has_window_ || capture == was_captured) return;
    if (capture) {
        ShowCursor(FALSE);
        SetCursor(nullptr);
        RECT rc{};
        GetClientRect(static_cast<HWND>(handle_.native_window), &rc);
        POINT tl{rc.left, rc.top}, br{rc.right, rc.bottom};
        ClientToScreen(static_cast<HWND>(handle_.native_window), &tl);
        ClientToScreen(static_cast<HWND>(handle_.native_window), &br);
        RECT clip{tl.x, tl.y, br.x, br.y};
        ClipCursor(&clip);
    } else {
        ClipCursor(nullptr);
        ShowCursor(TRUE);
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
    }
#else
    (void)was_captured;
#ifdef ISLWE_HAS_WAYLAND
    if (has_window_ && handle_.backend == WindowBackend::Wayland && linux_state_) {
        auto* st = static_cast<LinuxPlatformState*>(linux_state_);
        if (st->wl_disp && st->wl_ptr) {
            if (capture) {
                if (st->wl_ptr_enter_serial != 0u) {
                    wl_pointer_set_cursor(st->wl_ptr, st->wl_ptr_enter_serial, nullptr, 0, 0);
                }
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
                if (st->wl_ptr_constraints && st->wl_surf && !st->wl_locked_ptr) {
                    st->wl_locked_ptr = zwp_pointer_constraints_v1_lock_pointer(
                        st->wl_ptr_constraints, st->wl_surf, st->wl_ptr, nullptr,
                        ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
                }
                if (st->wl_rel_ptr_mgr && !st->wl_rel_ptr) {
                    st->wl_rel_ptr =
                        zwp_relative_pointer_manager_v1_get_relative_pointer(st->wl_rel_ptr_mgr, st->wl_ptr);
                    if (st->wl_rel_ptr) {
                        zwp_relative_pointer_v1_add_listener(st->wl_rel_ptr, &get_wl_rel_ptr_listener(), st);
                    }
                }
#endif
            } else {
#ifdef ISLWE_HAS_WAYLAND_RELATIVE_POINTER
                if (st->wl_rel_ptr) {
                    zwp_relative_pointer_v1_destroy(st->wl_rel_ptr);
                    st->wl_rel_ptr = nullptr;
                }
                if (st->wl_locked_ptr) {
                    zwp_locked_pointer_v1_destroy(st->wl_locked_ptr);
                    st->wl_locked_ptr = nullptr;
                }
#endif
            }
            wl_display_flush(st->wl_disp);
        }
    }
#endif
#ifdef ISLWE_HAS_XCB
    if (has_window_ && handle_.backend == WindowBackend::Xcb && linux_state_) {
        auto* st = static_cast<LinuxPlatformState*>(linux_state_);
        if (st->xcb_conn && st->xcb_win != 0) {
            if (capture) {
                const auto ck = xcb_grab_pointer(
                    st->xcb_conn, 1, st->xcb_win,
                    XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION,
                    XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, st->xcb_win, XCB_NONE, XCB_CURRENT_TIME);
                if (auto* rep = xcb_grab_pointer_reply(st->xcb_conn, ck, nullptr)) std::free(rep);
            } else {
                xcb_ungrab_pointer(st->xcb_conn, XCB_CURRENT_TIME);
            }
            xcb_flush(st->xcb_conn);
        }
    }
#endif
#endif
}

void Platform::set_title(std::string_view title) {
#ifdef _WIN32
    if (has_window_ && handle_.native_window) {
        const auto wt = utf8_to_wide(title);
        SetWindowTextW(static_cast<HWND>(handle_.native_window), wt.c_str());
    }
#else
    if (!has_window_ || !linux_state_) return;
    auto* st = static_cast<LinuxPlatformState*>(linux_state_);
#ifdef ISLWE_HAS_WAYLAND
    if (handle_.backend == WindowBackend::Wayland && st->wl_toplevel && st->wl_disp) {
        const std::string tstr(title);
        xdg_toplevel_set_title(st->wl_toplevel, tstr.c_str());
        wl_display_flush(st->wl_disp);
    }
#endif
#ifdef ISLWE_HAS_XCB
    if (handle_.backend == WindowBackend::Xcb && st->xcb_conn && st->xcb_win != 0) {
        xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8,
                            static_cast<std::uint32_t>(title.size()), title.data());
        if (st->net_wm_name_atom != 0 && st->utf8_string_atom != 0) {
            xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win, st->net_wm_name_atom,
                                st->utf8_string_atom, 8, static_cast<std::uint32_t>(title.size()), title.data());
        }
        xcb_flush(st->xcb_conn);
    }
#endif
    (void)st;
    (void)title;
#endif
}

void Platform::set_gamepad_button_map(const GamepadButtonMap& map) noexcept {
    pad_button_map_ = map;
#ifndef _WIN32
    if (linux_state_) {
        static_cast<LinuxPlatformState*>(linux_state_)->pad_decoder.set_button_map(map);
    }
#endif
}

void Platform::set_fullscreen(bool fullscreen) {
    if (!has_window_ || fullscreen == fullscreen_) return;
    fullscreen_ = fullscreen;
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(handle_.native_window);
    if (!hwnd) return;
    if (fullscreen_) {
        RECT wr{};
        if (GetWindowRect(hwnd, &wr)) {
            windowed_x_ = wr.left;
            windowed_y_ = wr.top;
            windowed_w_ = wr.right - wr.left;
            windowed_h_ = wr.bottom - wr.top;
        }
        windowed_style_ = static_cast<std::uint32_t>(GetWindowLongW(hwnd, GWL_STYLE));
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongW(hwnd, GWL_STYLE,
                           static_cast<LONG>(windowed_style_ & ~static_cast<std::uint32_t>(WS_OVERLAPPEDWINDOW)));
            SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, static_cast<LONG>(windowed_style_ ? windowed_style_ : WS_OVERLAPPEDWINDOW));
        SetWindowPos(hwnd, nullptr, windowed_x_, windowed_y_, windowed_w_, windowed_h_,
                     SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
#else
    if (!linux_state_) return;
    auto* st = static_cast<LinuxPlatformState*>(linux_state_);
#ifdef ISLWE_HAS_WAYLAND
    if (handle_.backend == WindowBackend::Wayland && st->wl_toplevel && st->wl_disp) {
        if (fullscreen_)
            xdg_toplevel_set_fullscreen(st->wl_toplevel, nullptr);
        else
            xdg_toplevel_unset_fullscreen(st->wl_toplevel);
        wl_display_flush(st->wl_disp);
    }
#endif
#ifdef ISLWE_HAS_XCB
    if (handle_.backend == WindowBackend::Xcb && st->xcb_conn && st->xcb_win != 0 && st->net_wm_state_atom != 0 &&
        st->net_wm_state_fullscreen_atom != 0) {
        xcb_client_message_event_t ev{};
        ev.response_type = XCB_CLIENT_MESSAGE;
        ev.format = 32;
        ev.window = st->xcb_win;
        ev.type = st->net_wm_state_atom;
        ev.data.data32[0] = fullscreen_ ? 1u : 0u;
        ev.data.data32[1] = st->net_wm_state_fullscreen_atom;
        ev.data.data32[2] = 0u;
        ev.data.data32[3] = 1u;
        xcb_send_event(st->xcb_conn, 0, st->xcb_root,
                       XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                       reinterpret_cast<const char*>(&ev));
        xcb_flush(st->xcb_conn);
    }
#endif
    (void)st;
#endif
}

std::uint32_t Platform::display_refresh_hz() const noexcept {
#ifdef _WIN32
    HWND hwnd = has_window_ ? static_cast<HWND>(handle_.native_window) : nullptr;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    const wchar_t* dev_name = nullptr;
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        dev_name = mi.szDevice;
    }
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(dev_name, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1u) {
        return static_cast<std::uint32_t>(dm.dmDisplayFrequency);
    }
    if (dev_name != nullptr && EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency > 1u) {
        return static_cast<std::uint32_t>(dm.dmDisplayFrequency);
    }
#endif
    return 0u;
}

std::uint64_t Platform::monotonic_time_us() noexcept {
#ifdef _WIN32
    LARGE_INTEGER freq{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    if (freq.QuadPart <= 0) return 0;
    return static_cast<std::uint64_t>((now.QuadPart * 1'000'000LL) / freq.QuadPart);
#else
    using clock = std::chrono::steady_clock;
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(clock::now().time_since_epoch()).count());
#endif
}

bool is_linux_js_gamepad_device(std::uint8_t num_axes, std::uint8_t num_buttons, const std::uint16_t* btn_map,
                                std::size_t btn_map_count) noexcept {
    if (num_axes < 2u || num_buttons < 4u || btn_map == nullptr) return false;
    constexpr std::uint16_t kBtnMouseMin = 0x110u;    // BTN_LEFT
    constexpr std::uint16_t kBtnMouseMax = 0x117u;    // BTN_TASK
    constexpr std::uint16_t kBtnJoystickMin = 0x120u; // BTN_TRIGGER
    constexpr std::uint16_t kBtnJoystickMax = 0x12fu; // BTN_DEAD
    constexpr std::uint16_t kBtnGamepadMin = 0x130u;  // BTN_SOUTH / BTN_GAMEPAD
    constexpr std::uint16_t kBtnGamepadMax = 0x13eu;  // BTN_THUMBR
    constexpr std::uint16_t kBtnDigiMin = 0x140u;     // BTN_TOOL_PEN
    constexpr std::uint16_t kBtnDigiMax = 0x14fu;     // BTN_TOOL_QUADTAP
    const std::size_t count = std::min<std::size_t>(num_buttons, btn_map_count);
    bool has_pad_or_joy = false;
    for (std::size_t i = 0u; i < count; ++i) {
        const std::uint16_t code = btn_map[i];
        if ((code >= kBtnMouseMin && code <= kBtnMouseMax) || (code >= kBtnDigiMin && code <= kBtnDigiMax)) {
            return false;
        }
        if ((code >= kBtnGamepadMin && code <= kBtnGamepadMax) ||
            (code >= kBtnJoystickMin && code <= kBtnJoystickMax)) {
            has_pad_or_joy = true;
        }
    }
    return has_pad_or_joy;
}

void LinuxGamepadDecoder::set_evdev_axis_range(std::uint16_t abs_code, std::int32_t min_val,
                                               std::int32_t max_val) noexcept {
    if (abs_code < ev_ranges_.size() && max_val > min_val) {
        ev_ranges_[abs_code] = EvdevAxisRange{min_val, max_val};
    }
}

void LinuxGamepadDecoder::reset() noexcept {
    js_axes_.fill(0);
    ev_axes_.fill(0.0f);
    prev_lt_down_ = false;
    prev_rt_down_ = false;
}

float LinuxGamepadDecoder::normalize_axis(std::int32_t v, EvdevAxisRange range) noexcept {
    const double span = static_cast<double>(range.max_val) - static_cast<double>(range.min_val);
    if (span <= 0.0) return 0.0f;
    const double mid = 0.5 * (static_cast<double>(range.min_val) + static_cast<double>(range.max_val));
    const double norm = (static_cast<double>(v) - mid) / (0.5 * span);
    if (std::fabs(norm) < 0.13) return 0.0f;
    return static_cast<float>(std::clamp(norm, -1.0, 1.0));
}

float LinuxGamepadDecoder::normalize_trigger(std::int32_t v, EvdevAxisRange range) noexcept {
    const double span = static_cast<double>(range.max_val) - static_cast<double>(range.min_val);
    if (span <= 0.0) return 0.0f;
    const double norm = (static_cast<double>(v) - static_cast<double>(range.min_val)) / span;
    if (norm < 0.12) return 0.0f;
    return static_cast<float>(std::clamp(norm, 0.0, 1.0));
}

void LinuxGamepadDecoder::apply_button(InputState& input, int vk, bool down) noexcept {
    apply_pad_vk_button(input, vk, down);
}

bool LinuxGamepadDecoder::poll_js(GamepadEventReader& reader, InputState& input) {
    LinuxJsEventPacket pkt{};
    for (;;) {
        const std::ptrdiff_t n = reader.read_bytes(&pkt, sizeof(pkt));
        if (n == 0) return false;
        if (n != static_cast<std::ptrdiff_t>(sizeof(pkt))) break;
        const std::uint8_t jtype = static_cast<std::uint8_t>(pkt.type & ~kJsEventInit);
        if (jtype == kJsEventAxis && pkt.number < js_axes_.size()) {
            js_axes_[pkt.number] = pkt.value;
        } else if (jtype == kJsEventButton) {
            const bool down = (pkt.value != 0);
            int vk = 0;
            if (pkt.number == 0u)
                vk = button_map_.south_vk;
            else if (pkt.number == 1u)
                vk = button_map_.east_vk;
            else if (pkt.number == 2u)
                vk = button_map_.west_vk;
            else if (pkt.number == 3u)
                vk = button_map_.north_vk;
            else if (pkt.number == 4u)
                vk = button_map_.lb_vk;
            else if (pkt.number == 5u)
                vk = button_map_.rb_vk;
            apply_button(input, vk, down);
        }
    }
    input.pad_connected = true;
    auto norm_js = [](std::int16_t v) -> float {
        if (std::abs(static_cast<int>(v)) < 4200) return 0.0f;
        return std::clamp(static_cast<float>(v) / 32767.0f, -1.0f, 1.0f);
    };
    auto norm_js_trig = [](std::int16_t v) -> float {
        const float n = (static_cast<float>(v) + 32767.0f) / 65534.0f;
        return (n < 0.12f) ? 0.0f : std::clamp(n, 0.0f, 1.0f);
    };
    input.pad_lx = norm_js(js_axes_[0]);
    input.pad_ly = -norm_js(js_axes_[1]);
    input.pad_rx = norm_js(js_axes_[3]);
    input.pad_ry = -norm_js(js_axes_[4]);
    input.pad_lt = norm_js_trig(js_axes_[2]);
    input.pad_rt = norm_js_trig(js_axes_[5]);
    const bool lt_down = (input.pad_lt >= 0.45f);
    const bool rt_down = (input.pad_rt >= 0.45f);
    if (lt_down != prev_lt_down_) {
        apply_button(input, button_map_.lt_vk, lt_down);
        prev_lt_down_ = lt_down;
    }
    if (rt_down != prev_rt_down_) {
        apply_button(input, button_map_.rt_vk, rt_down);
        prev_rt_down_ = rt_down;
    }
    return true;
}

bool LinuxGamepadDecoder::poll_evdev(GamepadEventReader& reader, InputState& input) {
    LinuxEvdevEventPacket pkt{};
    for (;;) {
        const std::ptrdiff_t n = reader.read_bytes(&pkt, sizeof(pkt));
        if (n == 0) return false;
        if (n != static_cast<std::ptrdiff_t>(sizeof(pkt))) break;
        if (pkt.type == kEvAbs) {
            if (pkt.code == kAbsX)
                ev_axes_[0] = normalize_axis(pkt.value, ev_ranges_[kAbsX]);
            else if (pkt.code == kAbsY)
                ev_axes_[1] = -normalize_axis(pkt.value, ev_ranges_[kAbsY]);
            else if (pkt.code == kAbsRx)
                ev_axes_[2] = normalize_axis(pkt.value, ev_ranges_[kAbsRx]);
            else if (pkt.code == kAbsRy)
                ev_axes_[3] = -normalize_axis(pkt.value, ev_ranges_[kAbsRy]);
            else if (pkt.code == kAbsZ)
                ev_axes_[4] = normalize_trigger(pkt.value, ev_ranges_[kAbsZ]);
            else if (pkt.code == kAbsRz)
                ev_axes_[5] = normalize_trigger(pkt.value, ev_ranges_[kAbsRz]);
        } else if (pkt.type == kEvKey) {
            const bool down = (pkt.value != 0);
            int vk = 0;
            if (pkt.code == kBtnSouth)
                vk = button_map_.south_vk;
            else if (pkt.code == kBtnEast)
                vk = button_map_.east_vk;
            else if (pkt.code == kBtnNorth)
                vk = button_map_.west_vk;
            else if (pkt.code == kBtnWest)
                vk = button_map_.north_vk;
            else if (pkt.code == kBtnTL)
                vk = button_map_.lb_vk;
            else if (pkt.code == kBtnTR)
                vk = button_map_.rb_vk;
            apply_button(input, vk, down);
        }
    }
    input.pad_connected = true;
    input.pad_lx = ev_axes_[0];
    input.pad_ly = ev_axes_[1];
    input.pad_rx = ev_axes_[2];
    input.pad_ry = ev_axes_[3];
    input.pad_lt = ev_axes_[4];
    input.pad_rt = ev_axes_[5];
    const bool lt_down = (input.pad_lt >= 0.45f);
    const bool rt_down = (input.pad_rt >= 0.45f);
    if (lt_down != prev_lt_down_) {
        apply_button(input, button_map_.lt_vk, lt_down);
        prev_lt_down_ = lt_down;
    }
    if (rt_down != prev_rt_down_) {
        apply_button(input, button_map_.rt_vk, rt_down);
        prev_rt_down_ = rt_down;
    }
    return true;
}

bool should_suppress_fatal_dialog(bool non_interactive_flag, bool env_no_messagebox, bool env_ci) noexcept {
    return non_interactive_flag || env_no_messagebox || env_ci;
}

bool show_fatal_error_dialog(std::string_view title, std::string_view message, bool suppress_ui) {
    auto env_equals_any = [](const char* name, std::string_view a, std::string_view b) -> bool {
#ifdef _WIN32
        char* val = nullptr;
        std::size_t len = 0;
        const bool ok = (_dupenv_s(&val, &len, name) == 0 && val != nullptr);
        const bool hit = ok && (std::string_view(val) == a || (!b.empty() && std::string_view(val) == b));
        std::free(val);
        return hit;
#else
        const char* val = std::getenv(name);
        if (!val) return false;
        const std::string_view sv(val);
        return sv == a || (!b.empty() && sv == b);
#endif
    };

    const bool env_no_mb = env_equals_any("ISLWE_NO_MESSAGEBOX", "1", "true");
    const bool env_ci = env_equals_any("CI", "true", "1") || env_equals_any("GITHUB_ACTIONS", "true", "1");
    if (should_suppress_fatal_dialog(suppress_ui, env_no_mb, env_ci)) {
        return false;
    }

#ifdef _WIN32
    const std::wstring wtitle = utf8_to_wide(title.empty() ? std::string_view("Procedural Dungeons") : title);
    const std::wstring wmsg = utf8_to_wide(message);
    (void)MessageBoxW(nullptr, wmsg.c_str(), wtitle.c_str(), MB_OK | MB_ICONERROR);
    return true;
#else
    (void)title;
    (void)message;
    return false;
#endif
}

} // namespace islwe::platform
