#include "islwe/platform/platform.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#else
#include <fcntl.h>
#include <unistd.h>
#ifdef ISLWE_HAS_LINUX_JOYSTICK
#include <linux/joystick.h>
#endif
#ifdef ISLWE_HAS_XCB
#include <xcb/xcb.h>
#endif
#ifdef ISLWE_HAS_WAYLAND
#include <wayland-client.h>
#endif
#endif

namespace islwe::platform {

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

LRESULT CALLBACK islwe_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Platform*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
    case WM_KEYDOWN:
        if (wp < 256u) {
            if (!in.keys[wp]) in.keys_pressed[wp] = true;
            in.keys[wp] = true;
        }
        return 0;
    case WM_KEYUP:
        if (wp < 256u) in.keys[wp] = false;
        return 0;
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
    case WM_MOUSEMOVE:
        in.mouse_x = static_cast<float>(static_cast<short>(LOWORD(lp)));
        in.mouse_y = static_cast<float>(static_cast<short>(HIWORD(lp)));
        return 0;
    case WM_INPUT: {
        // HID 0x01/0x02 raw mouse deltas (§17)
        UINT sz = 0;
        GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
        if (sz > 0 && sz <= 256u) {
            std::uint8_t buf[256];
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                if (raw->header.dwType == RIM_TYPEMOUSE) {
                    in.raw_mouse_dx += static_cast<float>(raw->data.mouse.lLastX);
                    in.raw_mouse_dy += static_cast<float>(raw->data.mouse.lLastY);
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

// Portable Linux evdev keycode -> ISLWE virtual keycode mapper (shared by Wayland & XCB fallback)
[[maybe_unused]] int map_evdev_key_to_vk(std::uint32_t ev_key) noexcept {
    switch (ev_key) {
    case 1:  return Platform::kKeyEscape;
    case 2:  return '1';
    case 3:  return '2';
    case 4:  return '3';
    case 5:  return '4';
    case 6:  return '5';
    case 7:  return '6';
    case 8:  return '7';
    case 9:  return '8';
    case 10: return '9';
    case 11: return '0';
    case 15: return Platform::kKeyTab;
    case 16: return 'Q';
    case 17: return 'W';
    case 18: return 'E';
    case 19: return 'R';
    case 20: return 'T';
    case 21: return 'Y';
    case 22: return 'U';
    case 23: return 'I';
    case 24: return 'O';
    case 25: return 'P';
    case 26: return '[';
    case 27: return ']';
    case 29: case 97: return Platform::kKeyCtrl;
    case 30: return 'A';
    case 31: return 'S';
    case 32: return 'D';
    case 33: return 'F';
    case 34: return 'G';
    case 35: return 'H';
    case 36: return 'J';
    case 37: return 'K';
    case 38: return 'L';
    case 42: case 54: return Platform::kKeyShift;
    case 44: return 'Z';
    case 45: return 'X';
    case 46: return 'C';
    case 47: return 'V';
    case 48: return 'B';
    case 49: return 'N';
    case 50: return 'M';
    case 57: return Platform::kKeySpace;
    case 59: case 60: case 61: case 62: case 63:
    case 64: case 65: case 66: case 67: case 68:
        return Platform::kKeyF1 + static_cast<int>(ev_key - 59u);
    case 87: return 0x7A; // F11
    case 88: return Platform::kKeyF12;
    case 103: return 0x26; // Up
    case 105: return 0x25; // Left
    case 106: return 0x27; // Right
    case 108: return 0x28; // Down
    default: return 0;
    }
}

[[maybe_unused]] int map_x11_keysym_to_vk(std::uint32_t sym) noexcept {
    if (sym >= 'a' && sym <= 'z') return static_cast<int>(sym - 'a' + 'A');
    if ((sym >= 'A' && sym <= 'Z') || (sym >= '0' && sym <= '9') || sym == '[' || sym == ']' || sym == ' ') {
        return static_cast<int>(sym);
    }
    switch (sym) {
    case 0xFF1Bu: return Platform::kKeyEscape;
    case 0xFF09u: return Platform::kKeyTab;
    case 0xFFE1u: case 0xFFE2u: return Platform::kKeyShift;
    case 0xFFE3u: case 0xFFE4u: return Platform::kKeyCtrl;
    case 0xFF51u: return 0x25; // Left
    case 0xFF52u: return 0x26; // Up
    case 0xFF53u: return 0x27; // Right
    case 0xFF54u: return 0x28; // Down
    default:
        if (sym >= 0xFFBEu && sym <= 0xFFC9u) {
            return Platform::kKeyF1 + static_cast<int>(sym - 0xFFBEu);
        }
        return 0;
    }
}

struct LinuxPlatformState {
    Platform* owner{nullptr};
    bool has_last_mouse{false};
    float last_mouse_x{0.0f};
    float last_mouse_y{0.0f};

    int js_fd{-1};
    std::uint32_t js_probe_counter{0};
    std::array<std::int16_t, 8> js_axes{};

#ifdef ISLWE_HAS_XCB
    xcb_connection_t* xcb_conn{nullptr};
    xcb_window_t xcb_win{0};
    xcb_atom_t wm_protocols_atom{0};
    xcb_atom_t wm_delete_atom{0};
    xcb_atom_t net_wm_name_atom{0};
    xcb_atom_t utf8_string_atom{0};
    std::array<std::uint32_t, 256> xcb_keysyms{};
#endif

#ifdef ISLWE_HAS_WAYLAND
    wl_display* wl_disp{nullptr};
    wl_registry* wl_reg{nullptr};
    wl_compositor* wl_comp{nullptr};
    wl_shell* wl_sh{nullptr};
    wl_surface* wl_surf{nullptr};
    wl_shell_surface* wl_sh_surf{nullptr};
    wl_seat* wl_st{nullptr};
    wl_pointer* wl_ptr{nullptr};
    wl_keyboard* wl_kbd{nullptr};
#endif
};

#ifdef ISLWE_HAS_WAYLAND
void wl_ptr_enter(void*, wl_pointer*, std::uint32_t, wl_surface*, wl_fixed_t sx, wl_fixed_t sy) {
    (void)sx; (void)sy;
}
void wl_ptr_leave(void*, wl_pointer*, std::uint32_t, wl_surface*) {}
void wl_ptr_motion(void* data, wl_pointer*, std::uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    auto& in = st->owner->mutable_input();
    const float mx = static_cast<float>(wl_fixed_to_double(sx));
    const float my = static_cast<float>(wl_fixed_to_double(sy));
    if (st->has_last_mouse) {
        in.raw_mouse_dx += (mx - st->last_mouse_x);
        in.raw_mouse_dy += (my - st->last_mouse_y);
    }
    st->last_mouse_x = mx;
    st->last_mouse_y = my;
    st->has_last_mouse = true;
    in.mouse_x = mx;
    in.mouse_y = my;
}
void wl_ptr_button(void* data, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button, std::uint32_t state_w) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    auto& in = st->owner->mutable_input();
    const bool down = (state_w == WL_POINTER_BUTTON_STATE_PRESSED);
    if (button == 0x110u) { // BTN_LEFT
        if (down && !in.lmb_down) in.lmb_pressed = true;
        in.lmb_down = down;
    } else if (button == 0x111u) { // BTN_RIGHT
        if (down && !in.rmb_down) in.rmb_pressed = true;
        in.rmb_down = down;
    }
}
void wl_ptr_axis(void*, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t) {}
void wl_ptr_frame(void*, wl_pointer*) {}
void wl_ptr_axis_source(void*, wl_pointer*, std::uint32_t) {}
void wl_ptr_axis_stop(void*, wl_pointer*, std::uint32_t, std::uint32_t) {}
void wl_ptr_axis_discrete(void*, wl_pointer*, std::uint32_t, std::int32_t) {}
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
void wl_ptr_axis_value120(void*, wl_pointer*, std::uint32_t, std::int32_t) {}
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
void wl_ptr_axis_relative_direction(void*, wl_pointer*, std::uint32_t, std::uint32_t) {}
#endif

const wl_pointer_listener kWlPointerListener = []() {
    wl_pointer_listener l{};
    l.enter = wl_ptr_enter;
    l.leave = wl_ptr_leave;
    l.motion = wl_ptr_motion;
    l.button = wl_ptr_button;
    l.axis = wl_ptr_axis;
    l.frame = wl_ptr_frame;
    l.axis_source = wl_ptr_axis_source;
    l.axis_stop = wl_ptr_axis_stop;
    l.axis_discrete = wl_ptr_axis_discrete;
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
    l.axis_value120 = wl_ptr_axis_value120;
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
    l.axis_relative_direction = wl_ptr_axis_relative_direction;
#endif
    return l;
}();

void wl_kbd_keymap(void*, wl_keyboard*, std::uint32_t, std::int32_t fd, std::uint32_t) {
    if (fd >= 0) close(fd);
}
void wl_kbd_enter(void*, wl_keyboard*, std::uint32_t, wl_surface*, wl_array*) {}
void wl_kbd_leave(void*, wl_keyboard*, std::uint32_t, wl_surface*) {}
void wl_kbd_key(void* data, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t key, std::uint32_t state_w) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !st->owner) return;
    const int vk = map_evdev_key_to_vk(key);
    if (vk > 0 && vk < 256) {
        auto& in = st->owner->mutable_input();
        const bool down = (state_w == WL_KEYBOARD_KEY_STATE_PRESSED);
        if (down && !in.keys[static_cast<std::size_t>(vk)]) {
            in.keys_pressed[static_cast<std::size_t>(vk)] = true;
        }
        in.keys[static_cast<std::size_t>(vk)] = down;
    }
}
void wl_kbd_modifiers(void*, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {}
void wl_kbd_repeat_info(void*, wl_keyboard*, std::int32_t, std::int32_t) {}

const wl_keyboard_listener kWlKeyboardListener = []() {
    wl_keyboard_listener l{};
    l.keymap = wl_kbd_keymap;
    l.enter = wl_kbd_enter;
    l.leave = wl_kbd_leave;
    l.key = wl_kbd_key;
    l.modifiers = wl_kbd_modifiers;
    l.repeat_info = wl_kbd_repeat_info;
    return l;
}();

void wl_seat_capabilities(void* data, wl_seat* seat, std::uint32_t caps) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st) return;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) != 0u && !st->wl_ptr) {
        st->wl_ptr = wl_seat_get_pointer(seat);
        if (st->wl_ptr) wl_pointer_add_listener(st->wl_ptr, &kWlPointerListener, st);
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0u && !st->wl_kbd) {
        st->wl_kbd = wl_seat_get_keyboard(seat);
        if (st->wl_kbd) wl_keyboard_add_listener(st->wl_kbd, &kWlKeyboardListener, st);
    }
}
void wl_seat_name(void*, wl_seat*, const char*) {}

const wl_seat_listener kWlSeatListener = []() {
    wl_seat_listener l{};
    l.capabilities = wl_seat_capabilities;
    l.name = wl_seat_name;
    return l;
}();

void wl_sh_ping(void*, wl_shell_surface* sh_surf, std::uint32_t serial) {
    wl_shell_surface_pong(sh_surf, serial);
}
void wl_sh_configure(void*, wl_shell_surface*, std::uint32_t, std::int32_t, std::int32_t) {}
void wl_sh_popup_done(void*, wl_shell_surface*) {}

const wl_shell_surface_listener kWlShellSurfListener = []() {
    wl_shell_surface_listener l{};
    l.ping = wl_sh_ping;
    l.configure = wl_sh_configure;
    l.popup_done = wl_sh_popup_done;
    return l;
}();

void wl_reg_global(void* data, wl_registry* reg, std::uint32_t name, const char* iface, std::uint32_t ver) {
    auto* st = static_cast<LinuxPlatformState*>(data);
    if (!st || !iface) return;
    if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
        st->wl_comp = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, std::min<std::uint32_t>(ver, 4u)));
    } else if (std::strcmp(iface, wl_shell_interface.name) == 0) {
        st->wl_sh = static_cast<wl_shell*>(wl_registry_bind(reg, name, &wl_shell_interface, 1u));
    } else if (std::strcmp(iface, wl_seat_interface.name) == 0) {
        st->wl_st = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, std::min<std::uint32_t>(ver, 5u)));
        if (st->wl_st) wl_seat_add_listener(st->wl_st, &kWlSeatListener, st);
    }
}
void wl_reg_remove(void*, wl_registry*, std::uint32_t) {}

const wl_registry_listener kWlRegistryListener = []() {
    wl_registry_listener l{};
    l.global = wl_reg_global;
    l.global_remove = wl_reg_remove;
    return l;
}();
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
    handle_ = NativeWindowHandle{};

    if (!cfg.video) {
        has_window_ = false;
        return true;
    }

#ifdef _WIN32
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
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }
    RECT rc{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    AdjustWindowRect(&rc, style, FALSE);

    const std::wstring wtitle = utf8_to_wide(cfg.title);
    HWND hwnd = CreateWindowExW(
        0, kClassName, wtitle.c_str(), style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return false;

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    // Register HID raw mouse input (UsagePage 0x01, Usage 0x02) (§17)
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = 0;
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    handle_.backend = WindowBackend::Win32;
    handle_.native_window = hwnd;
    handle_.native_instance = hinst;
    has_window_ = true;
    return true;
#else
    auto* st = new LinuxPlatformState();
    st->owner = this;
    linux_state_ = st;

    const char* force_xcb = std::getenv("ISLWE_FORCE_XCB");
    const char* force_wl  = std::getenv("ISLWE_FORCE_WAYLAND");
    const char* wl_env    = std::getenv("WAYLAND_DISPLAY");

#ifdef ISLWE_HAS_WAYLAND
    if ((!force_xcb || std::strcmp(force_xcb, "1") != 0) &&
        ((wl_env && wl_env[0] != '\0') || (force_wl && std::strcmp(force_wl, "1") == 0)))
    {
        st->wl_disp = wl_display_connect(nullptr);
        if (st->wl_disp) {
            st->wl_reg = wl_display_get_registry(st->wl_disp);
            if (st->wl_reg) {
                wl_registry_add_listener(st->wl_reg, &kWlRegistryListener, st);
                wl_display_roundtrip(st->wl_disp);
                wl_display_roundtrip(st->wl_disp);
            }
            const bool allow_bare_wl = (force_wl && std::strcmp(force_wl, "1") == 0);
            if (st->wl_comp && (st->wl_sh || allow_bare_wl)) {
                st->wl_surf = wl_compositor_create_surface(st->wl_comp);
                if (st->wl_surf) {
                    if (st->wl_sh) {
                        st->wl_sh_surf = wl_shell_get_shell_surface(st->wl_sh, st->wl_surf);
                        if (st->wl_sh_surf) {
                            wl_shell_surface_add_listener(st->wl_sh_surf, &kWlShellSurfListener, st);
                            wl_shell_surface_set_toplevel(st->wl_sh_surf);
                            wl_shell_surface_set_title(st->wl_sh_surf, cfg.title.c_str());
                        }
                    }
                    wl_surface_commit(st->wl_surf);
                    wl_display_flush(st->wl_disp);
                    handle_.backend = WindowBackend::Wayland;
                    handle_.native_window = st->wl_surf;
                    handle_.native_instance = st->wl_disp;
                    has_window_ = true;
                    return true;
                }
            }
            // Clean up partial Wayland connection and fall through to XCB / XWayland
            if (st->wl_kbd) { wl_keyboard_destroy(st->wl_kbd); st->wl_kbd = nullptr; }
            if (st->wl_ptr) { wl_pointer_destroy(st->wl_ptr); st->wl_ptr = nullptr; }
            if (st->wl_st)  { wl_seat_destroy(st->wl_st); st->wl_st = nullptr; }
            if (st->wl_sh)  { wl_shell_destroy(st->wl_sh); st->wl_sh = nullptr; }
            if (st->wl_comp){ wl_compositor_destroy(st->wl_comp); st->wl_comp = nullptr; }
            if (st->wl_reg) { wl_registry_destroy(st->wl_reg); st->wl_reg = nullptr; }
            wl_display_disconnect(st->wl_disp);
            st->wl_disp = nullptr;
        }
    }
#else
    (void)force_xcb;
    (void)force_wl;
    (void)wl_env;
#endif

#ifdef ISLWE_HAS_XCB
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
            const std::uint32_t values[2] = {
                screen->black_pixel,
                XCB_EVENT_MASK_EXPOSURE |
                XCB_EVENT_MASK_STRUCTURE_NOTIFY |
                XCB_EVENT_MASK_KEY_PRESS |
                XCB_EVENT_MASK_KEY_RELEASE |
                XCB_EVENT_MASK_BUTTON_PRESS |
                XCB_EVENT_MASK_BUTTON_RELEASE |
                XCB_EVENT_MASK_POINTER_MOTION
            };
            xcb_create_window(
                st->xcb_conn,
                XCB_COPY_FROM_PARENT,
                st->xcb_win,
                screen->root,
                0, 0,
                static_cast<std::uint16_t>(width_),
                static_cast<std::uint16_t>(height_),
                0,
                XCB_WINDOW_CLASS_INPUT_OUTPUT,
                screen->root_visual,
                mask,
                values);

            st->wm_protocols_atom = intern_xcb_atom(st->xcb_conn, "WM_PROTOCOLS");
            st->wm_delete_atom    = intern_xcb_atom(st->xcb_conn, "WM_DELETE_WINDOW");
            st->net_wm_name_atom  = intern_xcb_atom(st->xcb_conn, "_NET_WM_NAME");
            st->utf8_string_atom  = intern_xcb_atom(st->xcb_conn, "UTF8_STRING");

            if (st->wm_protocols_atom != 0 && st->wm_delete_atom != 0) {
                xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win,
                                    st->wm_protocols_atom, XCB_ATOM_ATOM, 32, 1, &st->wm_delete_atom);
            }

            // Query core X11 keyboard mapping table (zero extra keysyms library needed!)
            const xcb_keycode_t min_kc = setup->min_keycode;
            const xcb_keycode_t max_kc = setup->max_keycode;
            if (max_kc >= min_kc) {
                const std::uint8_t kc_count = static_cast<std::uint8_t>(max_kc - min_kc + 1u);
                const auto km_ck = xcb_get_keyboard_mapping(st->xcb_conn, min_kc, kc_count);
                if (xcb_get_keyboard_mapping_reply_t* km_rep = xcb_get_keyboard_mapping_reply(st->xcb_conn, km_ck, nullptr)) {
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
#endif

    shutdown();
    return false;
#endif
}

void Platform::shutdown() {
#ifdef _WIN32
    if (handle_.native_window) {
        DestroyWindow(static_cast<HWND>(handle_.native_window));
        handle_.native_window = nullptr;
    }
#else
    if (linux_state_) {
        auto* st = static_cast<LinuxPlatformState*>(linux_state_);
        if (st->js_fd >= 0) {
            close(st->js_fd);
            st->js_fd = -1;
        }
#ifdef ISLWE_HAS_WAYLAND
        if (st->wl_sh_surf) wl_shell_surface_destroy(st->wl_sh_surf);
        if (st->wl_surf)    wl_surface_destroy(st->wl_surf);
        if (st->wl_kbd)     wl_keyboard_destroy(st->wl_kbd);
        if (st->wl_ptr)     wl_pointer_destroy(st->wl_ptr);
        if (st->wl_st)      wl_seat_destroy(st->wl_st);
        if (st->wl_sh)      wl_shell_destroy(st->wl_sh);
        if (st->wl_comp)    wl_compositor_destroy(st->wl_comp);
        if (st->wl_reg)     wl_registry_destroy(st->wl_reg);
        if (st->wl_disp)    wl_display_disconnect(st->wl_disp);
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
    has_window_ = false;
}

void Platform::poll_events() {
    input_.keys_pressed.fill(false);
    input_.lmb_pressed = false;
    input_.rmb_pressed = false;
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
    }

    // Poll XInput controller 0 (§17)
    XINPUT_STATE xst{};
    if (XInputGetState(0, &xst) == ERROR_SUCCESS) {
        input_.pad_connected = true;
        auto norm_axis = [](SHORT v, SHORT dz) -> float {
            if (std::abs(v) < dz) return 0.0f;
            return std::clamp(static_cast<float>(v) / 32767.0f, -1.0f, 1.0f);
        };
        input_.pad_lx = norm_axis(xst.Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
        input_.pad_ly = norm_axis(xst.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
        input_.pad_rx = norm_axis(xst.Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
        input_.pad_ry = norm_axis(xst.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    } else {
        input_.pad_connected = false;
        input_.pad_lx = input_.pad_ly = input_.pad_rx = input_.pad_ry = 0.0f;
    }
#else
    if (!linux_state_) return;
    auto* st = static_cast<LinuxPlatformState*>(linux_state_);

#ifdef ISLWE_HAS_WAYLAND
    if (handle_.backend == WindowBackend::Wayland && st->wl_disp) {
        wl_display_dispatch_pending(st->wl_disp);
        wl_display_flush(st->wl_disp);
        if (wl_display_prepare_read(st->wl_disp) == 0) {
            wl_display_read_events(st->wl_disp);
            wl_display_dispatch_pending(st->wl_disp);
        }
    }
#endif

#ifdef ISLWE_HAS_XCB
    if (handle_.backend == WindowBackend::Xcb && st->xcb_conn) {
        while (xcb_generic_event_t* ev = xcb_poll_for_event(st->xcb_conn)) {
            const std::uint8_t rt = ev->response_type & ~0x80u;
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
                        std::fabs(my - cy) > static_cast<float>(height_) * 0.25f)
                    {
                        xcb_warp_pointer(st->xcb_conn, XCB_NONE, st->xcb_win, 0, 0, 0, 0,
                                         static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy));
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

#ifdef ISLWE_HAS_LINUX_JOYSTICK
    if (st->js_fd < 0 && (st->js_probe_counter++ % 120u) == 0u) {
        st->js_fd = open("/dev/input/js0", O_RDONLY | O_NONBLOCK);
    }
    if (st->js_fd >= 0) {
        js_event je{};
        for (;;) {
            const ssize_t n = read(st->js_fd, &je, sizeof(je));
            if (n != static_cast<ssize_t>(sizeof(je))) {
                if (n == 0) {
                    close(st->js_fd);
                    st->js_fd = -1;
                }
                break;
            }
            const std::uint8_t jtype = static_cast<std::uint8_t>(je.type & ~JS_EVENT_INIT);
            if (jtype == JS_EVENT_AXIS && je.number < st->js_axes.size()) {
                st->js_axes[je.number] = je.value;
            } else if (jtype == JS_EVENT_BUTTON) {
                const bool down = (je.value != 0);
                // Standard Linux gamepad buttons: 0=South(Jump/Space), 1=East(Crouch/C), 2=West(Interact/E), 3=North(Hammer/H)
                int vk = 0;
                if (je.number == 0) vk = Platform::kKeySpace;
                else if (je.number == 1) vk = 'C';
                else if (je.number == 2) vk = 'E';
                else if (je.number == 3) vk = 'H';
                if (vk > 0) {
                    if (down && !input_.keys[static_cast<std::size_t>(vk)]) {
                        input_.keys_pressed[static_cast<std::size_t>(vk)] = true;
                    }
                    input_.keys[static_cast<std::size_t>(vk)] = down;
                }
            }
        }
        if (st->js_fd >= 0) {
            input_.pad_connected = true;
            auto norm_js = [](std::int16_t v) -> float {
                if (std::abs(static_cast<int>(v)) < 4200) return 0.0f;
                return std::clamp(static_cast<float>(v) / 32767.0f, -1.0f, 1.0f);
            };
            input_.pad_lx =  norm_js(st->js_axes[0]);
            input_.pad_ly = -norm_js(st->js_axes[1]);
            input_.pad_rx =  norm_js(st->js_axes[3]);
            input_.pad_ry = -norm_js(st->js_axes[4]);
        } else {
            input_.pad_connected = false;
            input_.pad_lx = input_.pad_ly = input_.pad_rx = input_.pad_ry = 0.0f;
        }
    }
#endif
#endif
}

void Platform::set_mouse_capture(bool capture) {
    input_.mouse_captured = capture;
#ifdef _WIN32
    if (!has_window_) return;
    if (capture) {
        ShowCursor(FALSE);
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
    }
#else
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
    if (handle_.backend == WindowBackend::Wayland && st->wl_sh_surf) {
        const std::string s(title);
        wl_shell_surface_set_title(st->wl_sh_surf, s.c_str());
        wl_display_flush(st->wl_disp);
    }
#endif
#ifdef ISLWE_HAS_XCB
    if (handle_.backend == WindowBackend::Xcb && st->xcb_conn && st->xcb_win != 0) {
        xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win,
                            XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8,
                            static_cast<std::uint32_t>(title.size()), title.data());
        if (st->net_wm_name_atom != 0 && st->utf8_string_atom != 0) {
            xcb_change_property(st->xcb_conn, XCB_PROP_MODE_REPLACE, st->xcb_win,
                                st->net_wm_name_atom, st->utf8_string_atom, 8,
                                static_cast<std::uint32_t>(title.size()), title.data());
        }
        xcb_flush(st->xcb_conn);
    }
#endif
    (void)st;
    (void)title;
#endif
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

} // namespace islwe::platform
