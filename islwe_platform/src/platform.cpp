#include "islwe/platform/platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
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
#endif

Platform::~Platform() {
    shutdown();
}

bool Platform::init(const WindowConfig& cfg) {
    shutdown();
    width_ = cfg.width;
    height_ = cfg.height;
    input_ = InputState{};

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

    handle_.native_window = hwnd;
    handle_.native_instance = hinst;
    has_window_ = true;
    return true;
#else
    has_window_ = false;
    if (cfg.video) {
        return false;
    }
    return true;
#endif
}

void Platform::shutdown() {
#ifdef _WIN32
    if (handle_.native_window) {
        DestroyWindow(static_cast<HWND>(handle_.native_window));
        handle_.native_window = nullptr;
    }
#endif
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
#endif
}

void Platform::set_title(std::string_view title) {
#ifdef _WIN32
    if (has_window_ && handle_.native_window) {
        const auto wt = utf8_to_wide(title);
        SetWindowTextW(static_cast<HWND>(handle_.native_window), wt.c_str());
    }
#else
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
