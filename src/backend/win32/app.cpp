// Miune — App's window on Windows: message pump, input, and frame loop.
#include "miune/app.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <windowsx.h>

#ifdef MIUNE_HAS_VULKAN
#include "miune/backend/vulkan/vulkan_canvas.hpp"
#endif
#include "miune/backend/win32/d2d_canvas.hpp"
#include "miune/core/clipboard.hpp"
#include "miune/core/utf8.hpp"
#include "../paint_frame.hpp"

namespace miune { inline namespace v1 {

namespace {
constexpr wchar_t kClassName[] = L"MiuneWindow";
constexpr UINT_PTR kTickTimer = 1;     // fixed tick (AppOptions::timerIntervalMs)
constexpr UINT_PTR kCoroutineTimer = 2;   // one-shot: the next coroutine is due
constexpr UINT_PTR kPostTimer = 3;     // looks for more posted functions
constexpr UINT kPostedMessage = WM_APP + 1;   // the first one was posted

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                        nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), len);
    return out;
}

std::string wideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    const int size = static_cast<int>(s.size());
    const int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), size, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), size, out.data(), len, nullptr, nullptr);
    return out;
}

// The app mode in the Colors settings of Windows.
bool systemIsDark() {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0; // stays 1 where Windows has no such setting
}

// The clipboard of Windows, whose lines end with CR LF.
class SystemClipboard : public detail::Clipboard {
public:
    void setWindow(HWND window) { m_window = window; }

    void write(std::string text) override {
        std::string lines;
        lines.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) lines.push_back('\r');
            lines.push_back(text[i]);
        }
        const std::wstring wide = utf8ToWide(lines);
        const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
        const Opened opened(m_window);
        if (!opened.ok) return;
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!memory) return;
        if (void* data = GlobalLock(memory)) {
            std::memcpy(data, wide.c_str(), bytes);
            GlobalUnlock(memory);
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, memory)) return;   // Windows owns it now
        }
        GlobalFree(memory);
    }

    std::string read() override {
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return {};
        const Opened opened(m_window);
        if (!opened.ok) return {};
        HANDLE memory = GetClipboardData(CF_UNICODETEXT);
        const auto* data = memory ? static_cast<const wchar_t*>(GlobalLock(memory)) : nullptr;
        if (!data) return {};
        std::string text = wideToUtf8({data, wcsnlen(data, GlobalSize(memory) / sizeof(wchar_t))});
        GlobalUnlock(memory);
        return text;
    }

private:
    // Another program may hold it for a moment.
    struct Opened {
        explicit Opened(HWND window) {
            for (int attempt = 0; attempt < 10 && !ok; ++attempt) {
                if (attempt > 0) Sleep(10);
                ok = OpenClipboard(window) != FALSE;
            }
        }
        ~Opened() {
            if (ok) CloseClipboard();
        }
        Opened(const Opened&) = delete;
        Opened& operator=(const Opened&) = delete;
        bool ok = false;
    };

    HWND m_window = nullptr;
};

// The held modifier keys. AltGr is Ctrl+Alt on Windows; it is reported as
// Mods::Alt too, so handlers can tell a Ctrl shortcut from AltGr
// character input (e.g. the Polish ą = AltGr+a must NOT become Ctrl+A
// select-all).
Mods heldModifiers() {
    Mods m;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= Mods::Shift;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= Mods::Ctrl;
    if (GetKeyState(VK_MENU) & 0x8000) m |= Mods::Alt;
    return m;
}

// The character a key types with the current layout and Shift, but without
// Ctrl or Alt (KeyEvent::ch); 0 for keys that type nothing printable. Flag 4
// keeps the keyboard state as it is, so a pending dead key still works.
char32_t keyChar(WPARAM vk, LPARAM lp) {
    BYTE state[256] = {};
    if (!GetKeyboardState(state)) return 0;
    for (int k : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU})
        state[k] = 0;
    const UINT scan = (static_cast<UINT>(lp) >> 16) & 0x1FF;
    WCHAR buf[4] = {};
    const int n = ToUnicodeEx(static_cast<UINT>(vk), scan, state, buf, 4, 4,
                              GetKeyboardLayout(0));
    if (n <= 0) return 0;
    char32_t c = buf[0];
    if (c >= 0xD800 && c <= 0xDBFF) {
        if (n < 2 || buf[1] < 0xDC00 || buf[1] > 0xDFFF) return 0;
        c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<char32_t>(buf[1]) - 0xDC00);
    }
    if (c < 0x20 || c == 0x7F || (c >= 0xDC00 && c <= 0xDFFF)) return 0;
    return c;
}

// Drop the character messages TranslateMessage made from a key that was
// used, so a shortcut key does not also type. They are queued right behind
// it, ahead of any later key.
void dropKeyChars(HWND hwnd) {
    MSG m;
    while (PeekMessageW(&m, hwnd, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE) &&
           (m.message == WM_CHAR || m.message == WM_SYSCHAR)) {
        PeekMessageW(&m, hwnd, m.message, m.message, PM_REMOVE);
    }
}

// Windows has no grab hands, so they are drawn here: 16 by 16 at 100%, with a
// black outline ('X') and white inside ('o').
constexpr const char* kOpenHand[16] = {
    "................",
    ".......XX.......",
    "...XX.XooXXX....",
    "..XooXXooXooX...",
    "..XooXXooXooX.X.",
    "...XooXooXooXXoX",
    "...XooXooXooXooX",
    ".XX.XoooooooXooX",
    "XooXXooooooooooX",
    "XoooXoooooooooX.",
    ".XoooooooooooooX",
    "..XooooooooooooX",
    "..XoooooooooooX.",
    "...XooooooooooX.",
    "....XoooooooooX.",
    ".....XoooooooX..",
};
constexpr const char* kClosedHand[16] = {
    "................",
    "................",
    "................",
    "....XX.XX.XX....",
    "...XooXooXooXX..",
    "...XooXooXooXoX.",
    "...XooXooXooXoX.",
    ".XXXoooooooooooX",
    "XooXoooooooooooX",
    "XoooooooooooooX.",
    ".XooooooooooooX.",
    "..XoooooooooooX.",
    "...XooooooooooX.",
    "....XooooooooX..",
    ".....XoooooooX..",
    "................",
};

// A cursor of the system's cursor size from 16 by 16 art, scaled by whole
// pixels; the hotspot is in its middle.
HCURSOR drawnCursor(const char* const* art, UINT dpi) {
    const int size = std::max(16, GetSystemMetricsForDpi(SM_CXCURSOR, dpi));
    const int s = std::max(1, std::min((size + 16) / 32, size / 16));
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;   // top-down rows
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS,
                                     &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits) return nullptr;
    auto* px = static_cast<std::uint32_t*>(bits);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const char c = x < 16 * s && y < 16 * s ? art[y / s][x / s] : '.';
            px[static_cast<std::size_t>(y) * size + x] =
                c == 'X' ? 0xFF000000u : c == 'o' ? 0xFFFFFFFFu : 0u;
        }
    }
    // The alpha of the color bitmap decides; the mask only has to exist.
    const std::vector<std::uint8_t> zeros(static_cast<std::size_t>((size + 15) / 16) * 2 * size);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, zeros.data());
    ICONINFO ii{};
    ii.fIcon = FALSE;
    ii.xHotspot = static_cast<DWORD>(8 * s);
    ii.yHotspot = static_cast<DWORD>(8 * s);
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HCURSOR cursor = mask ? CreateIconIndirect(&ii) : nullptr;
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return cursor;
}

// The Windows cursor for c at the given DPI. Drawn ones are made once per size
// and kept for the whole run.
HCURSOR cursorHandle(Cursor c, UINT dpi) {
    LPCTSTR id = IDC_ARROW;
    switch (c) {
        case Cursor::Grab:
        case Cursor::Grabbing: {
            static std::map<std::pair<int, UINT>, HCURSOR> drawn;
            const auto key = std::make_pair(static_cast<int>(c), dpi);
            auto it = drawn.find(key);
            if (it == drawn.end()) {
                it = drawn.emplace(key, drawnCursor(c == Cursor::Grab ? kOpenHand : kClosedHand,
                                                    dpi)).first;
            }
            if (it->second) return it->second;
            id = IDC_HAND;   // could not draw it
            break;
        }
        case Cursor::Default:
        case Cursor::Arrow: id = IDC_ARROW; break;
        case Cursor::Hand: id = IDC_HAND; break;
        case Cursor::Crosshair: id = IDC_CROSS; break;
        case Cursor::Text: id = IDC_IBEAM; break;
        case Cursor::Move: id = IDC_SIZEALL; break;
        case Cursor::ResizeHorizontal: id = IDC_SIZEWE; break;
        case Cursor::ResizeVertical: id = IDC_SIZENS; break;
        case Cursor::ResizeDiagonal: id = IDC_SIZENWSE; break;
        case Cursor::ResizeAntiDiagonal: id = IDC_SIZENESW; break;
        case Cursor::Wait: id = IDC_WAIT; break;
        case Cursor::NotAllowed: id = IDC_NO; break;
    }
    return LoadCursor(nullptr, id);
}
} // namespace

struct App::Window {
    Window(AppOptions options, Composer::RootFn root);
    ~Window();

    int run();
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void startCanvas();
    void onPaint();
    void onMouse(UINT msg, int px, int py);
    void onChar(WPARAM wp);
    void updateViewport();
    void invalidateIfNeeded();
    void updateTitleBar(); // dark or light, as the background of the theme
    void updateCursor();   // shows Composer::cursor() when it changed
    void scheduleCoroutineTimer();

    int toDipX(int px) const;
    int toDipY(int py) const;

    AppOptions cfg_;
    HWND hwnd_ = nullptr;
    SystemClipboard clipboard_;
    std::unique_ptr<Canvas> canvas_;
    Composer composer_;
    bool trackingMouse_ = false;
    int heldButtons_ = 0;   // PointerButton bits; the mouse is captured while any is
    Cursor shownCursor_ = Cursor::Default;
    WCHAR pendingHighSurrogate_ = 0;   // first half of an in-flight UTF-16 pair
    int viewportW_ = 0;
    int viewportH_ = 0;
    std::optional<bool> darkTitleBar_;
};

App::Window::Window(AppOptions options, Composer::RootFn root)
    : cfg_(std::move(options)), composer_(std::move(root)) {
    composer_.windowTheme() = cfg_.theme;
    if (cfg_.onError) composer_.setErrorHandler(std::move(cfg_.onError));
    // The canvas provides both rendering and text measurement.
    // Text measurement must use the real metrics for BOTH layout and
    // interaction (caret placement, auto-scroll); without it the composer
    // would fall back to a 7px/char estimate and the caret would drift.
#ifdef MIUNE_HAS_VULKAN
    if (cfg_.backend == Backend::Vulkan) {
        canvas_ = std::make_unique<VulkanCanvas>();
    } else
#endif
    {
        canvas_ = std::make_unique<D2DCanvas>();
    }
    composer_.setMeasureCanvas(canvas_.get());
}

App::Window::~Window() {
    if (hwnd_) DestroyWindow(hwnd_);
}

int App::Window::run() {
    // Per-monitor DPI awareness (best effort; ignored on older systems).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HINSTANCE hInst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::Window::wndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = nullptr;   // the canvas paints; avoid flicker
    wc.lpszClassName = kClassName;
    // An earlier App in this process has already registered the class.
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        std::fprintf(stderr, "RegisterClassExW failed: %lu\n", GetLastError());
        return 1;
    }

    const UINT dpi = GetDpiForSystem();
    RECT frame{0, 0, MulDiv(cfg_.width, static_cast<int>(dpi), 96),
               MulDiv(cfg_.height, static_cast<int>(dpi), 96)};
    // CreateWindowExW takes the size with the title bar and the borders.
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

    const std::wstring title = utf8ToWide(cfg_.title);
    hwnd_ = CreateWindowExW(0, kClassName, title.c_str(),
                            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                            frame.right - frame.left, frame.bottom - frame.top, nullptr, nullptr, hInst, this);
    if (!hwnd_) {
        std::fprintf(stderr, "CreateWindowExW failed: %lu\n", GetLastError());
        return 1;
    }
    clipboard_.setWindow(hwnd_);
    const detail::UseClipboard useClipboard(clipboard_);

    if (cfg_.timerIntervalMs > 0) {
        SetTimer(hwnd_, kTickTimer, static_cast<UINT>(cfg_.timerIntervalMs), nullptr);
    }

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);

    MSG msg{};
    // Run until WM_QUIT itself: it carries the exit code, and leaving it in the
    // queue would end the next App of this process at once.
    BOOL got = 0;
    while ((got = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return got == 0 ? static_cast<int>(msg.wParam) : 1;
}

LRESULT CALLBACK App::Window::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handleMessage(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::Window::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCREATE:
            hwnd_ = hwnd;
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_CREATE:
            hwnd_ = hwnd;
            composer_.setSystemIsDark(systemIsDark());
            updateTitleBar();
            startCanvas();
            updateViewport();
            composer_.setPostWake([hwnd] { PostMessageW(hwnd, kPostedMessage, 0, 0); });
            return 0;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) return 0;   // nothing to draw on
            canvas_->resize(hwnd_);
            updateViewport();
            invalidateIfNeeded();
            return 0;
        case WM_DPICHANGED: {
            // Moved to a monitor with another scale (or the scale was changed):
            // take the suggested window rect, which keeps the logical size.
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left,
                         r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            // No WM_SIZE arrives when the pixel size stays the same.
            canvas_->resize(hwnd_);
            updateViewport();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT:
            onPaint();
            return 0;
        case WM_SETTINGCHANGE:
            composer_.setSystemIsDark(systemIsDark());
            invalidateIfNeeded();
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_ERASEBKGND:
            return 1;   // the canvas owns the pixels; skip GDI erasing (no flicker)
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            onMouse(msg, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_CAPTURECHANGED:
            // Taken away (Alt+Tab, a dialog): the button's release will not be
            // seen. Our own ReleaseCapture() comes with no button held.
            if (heldButtons_ != 0) {
                heldButtons_ = 0;
                composer_.handleMouseCancel();
                invalidateIfNeeded();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            // lp is in screen coordinates; convert to client DIPs. Shift+wheel
            // scrolls horizontally (common convention).
            const float notches =
                static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
            const bool horizontal = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            composer_.handleMouseWheel(toDipX(pt.x), toDipY(pt.y), notches,
                                       horizontal, heldModifiers());
            invalidateIfNeeded();
            return 0;
        }
        case WM_MOUSEHWHEEL: {
            // Positive means right here, but left for handleMouseWheel.
            const float notches =
                -static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            composer_.handleMouseWheel(toDipX(pt.x), toDipY(pt.y), notches,
                                       /*horizontal=*/true, heldModifiers());
            invalidateIfNeeded();
            return 0;
        }
        case WM_SETCURSOR:
            // Over the client area the elements choose; the frame keeps its own.
            if (LOWORD(lp) == HTCLIENT && reinterpret_cast<HWND>(wp) == hwnd_) {
                shownCursor_ = composer_.cursor();
                SetCursor(cursorHandle(shownCursor_, GetDpiForWindow(hwnd_)));
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            composer_.handleMouseLeave();
            invalidateIfNeeded();
            return 0;
        // Windows delivers posted messages before input and WM_PAINT. One for
        // each posted function would let a busy thread freeze the window, so
        // after the first, a timer (which comes last) looks for more until
        // there are none, and so does every paint.
        case kPostedMessage:
            SetTimer(hwnd_, kPostTimer, USER_TIMER_MINIMUM, nullptr);
            composer_.runPosted();
            invalidateIfNeeded();
            return 0;
        case WM_TIMER:
            if (wp == kPostTimer) {
                if (!composer_.runPosted()) KillTimer(hwnd, kPostTimer);
                invalidateIfNeeded();
                return 0;
            }
            composer_.runCoroutines(static_cast<long long>(GetTickCount64()));
            invalidateIfNeeded();
            scheduleCoroutineTimer();
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {   // SYS: with Alt held, or F10
            const bool repeat = (lp & (1 << 30)) != 0;
            const bool used =
                composer_.handleKeyDown(static_cast<Key>(wp), heldModifiers(),
                                        keyChar(wp, lp), repeat);
            if (used) dropKeyChars(hwnd_);
            invalidateIfNeeded();
            if (used) return 0;
            // Escape first drops focus (if any); only an Escape nothing used,
            // with nothing focused, closes the window.
            if (msg == WM_KEYDOWN && wp == VK_ESCAPE && !repeat)
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            // Unused Alt keys keep their system meaning (Alt+F4, Alt+Space).
            if (msg == WM_SYSKEYDOWN) return DefWindowProcW(hwnd, msg, wp, lp);
            return 0;
        }
        case WM_CHAR:
            onChar(wp);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            // What the screen keeps goes now, before run() returns, not when
            // the App does.
            composer_.close();
            PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY:
            composer_.setPostWake(nullptr);
            hwnd_ = nullptr;   // ~App must not destroy it a second time
            return DefWindowProcW(hwnd, msg, wp, lp);
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

// Starts the canvas on the window, again after a lost device. Where Vulkan
// cannot start or was not built in, Direct2D draws instead.
void App::Window::startCanvas() {
    if (cfg_.backend != Backend::Vulkan) {
        canvas_->init(hwnd_);
        return;
    }
#ifdef MIUNE_HAS_VULKAN
    if (canvas_->init(hwnd_)) return;
    canvas_ = std::make_unique<D2DCanvas>();
    composer_.setMeasureCanvas(canvas_.get());
    const char* message = "Vulkan could not start, drawing with Direct2D";
#else
    const char* message = "Miune was built without Vulkan, drawing with Direct2D";
#endif
    cfg_.backend = Backend::D2D;
    canvas_->init(hwnd_);
    composer_.reportError(message);
}

void App::Window::onPaint() {
    composer_.runPosted();
    if (!hwnd_) return;   // a posted function closed it
    PAINTSTRUCT ps{};
    BeginPaint(hwnd_, &ps);
    // A recreated render target starts blank: the next frame MUST repaint
    // everything, ignoring any partial dirty region.
    const bool canvasRecreated = !canvas_->ok();
    if (canvasRecreated) startCanvas();
    composer_.runCoroutines(static_cast<long long>(GetTickCount64()));
    const bool canvasOk = canvas_->ok();
    if (composer_.update() || canvasRecreated) {
        // MIUNE_FULL_PAINT=1 forces a full redraw every frame (debugging the
        // dirty-region path).
        const bool fullPaint =
            canvasRecreated || GetEnvironmentVariableA("MIUNE_FULL_PAINT", nullptr, 0) > 0;
        detail::paintFrame(composer_, *canvas_, {viewportW_, viewportH_},
                           static_cast<float>(GetDpiForWindow(hwnd_)) / 96.f, fullPaint);
        // The device was lost during this frame: paint again on a new one.
        if (canvasOk && !canvas_->ok()) InvalidateRect(hwnd_, nullptr, FALSE);
    }
    EndPaint(hwnd_, &ps);
    updateTitleBar();        // the theme may have changed
    updateCursor();          // the elements under the mouse may have changed
    scheduleCoroutineTimer();   // composition may have launched or cancelled coroutines
}

void App::Window::updateTitleBar() {
    const Color c = composer_.background();
    const bool dark = c.r * 299 + c.g * 587 + c.b * 114 < 128 * 1000;
    if (darkTitleBar_ == dark) return;
    darkTitleBar_ = dark;
    const BOOL value = dark;
    // An older Windows does not know it, and keeps the light one.
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
}

// Arms a one-shot timer for the moment the next coroutine is due, so coroutines run
// without input or a fixed tick. With nothing pending no timer exists and the
// window stays idle.
void App::Window::scheduleCoroutineTimer() {
    if (cfg_.timerIntervalMs > 0) return;   // the fixed tick drives coroutines
    const long long due = composer_.nextCoroutineDeadlineMs();
    if (due < 0) {
        KillTimer(hwnd_, kCoroutineTimer);
        return;
    }
    const long long wait = due - static_cast<long long>(GetTickCount64());
    SetTimer(hwnd_, kCoroutineTimer,
             static_cast<UINT>(std::clamp<long long>(wait, USER_TIMER_MINIMUM,
                                                     USER_TIMER_MAXIMUM)),
             nullptr);
}

void App::Window::onMouse(UINT msg, int px, int py) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        TrackMouseEvent(&tme);
        trackingMouse_ = true;
    }
    const int x = toDipX(px);
    const int y = toDipY(py);
    const Mods mods = heldModifiers();
    const auto down = [&](PointerButton b) {
        heldButtons_ |= static_cast<int>(b);
        SetCapture(hwnd_);
        composer_.setDoubleClickTime(GetDoubleClickTime());
        composer_.handleMouseDown(x, y, b, mods, static_cast<DWORD>(GetMessageTime()));
    };
    const auto up = [&](PointerButton b) {
        heldButtons_ &= ~static_cast<int>(b);
        if (heldButtons_ == 0) ReleaseCapture();
        composer_.handleMouseUp(x, y, b, mods);
    };
    switch (msg) {
        case WM_MOUSEMOVE:   composer_.handleMouseMove(x, y, mods); break;
        case WM_LBUTTONDOWN: down(PointerButton::Left); break;
        case WM_LBUTTONUP:   up(PointerButton::Left); break;
        case WM_RBUTTONDOWN: down(PointerButton::Right); break;
        case WM_RBUTTONUP:   up(PointerButton::Right); break;
        case WM_MBUTTONDOWN: down(PointerButton::Middle); break;
        case WM_MBUTTONUP:   up(PointerButton::Middle); break;
        default: break;
    }
    invalidateIfNeeded();
}

void App::Window::onChar(WPARAM wp) {
    // WM_CHAR delivers UTF-16 code units; a supplementary character arrives
    // as a surrogate pair (two messages). Control characters come through
    // WM_KEYDOWN instead and are edited by handleKeyDown, so drop them here.
    const WCHAR w = static_cast<WCHAR>(wp);
    if (w < 0x20 || w == 0x7F) return;
    uint32_t cp = 0;
    if (w >= 0xD800 && w <= 0xDBFF) {
        pendingHighSurrogate_ = w;
        return;
    }
    if (w >= 0xDC00 && w <= 0xDFFF) {
        if (!pendingHighSurrogate_) return;
        cp = 0x10000 +
             ((static_cast<uint32_t>(pendingHighSurrogate_) - 0xD800) << 10) +
             (static_cast<uint32_t>(w) - 0xDC00);
        pendingHighSurrogate_ = 0;
    } else {
        pendingHighSurrogate_ = 0;
        cp = static_cast<uint32_t>(w);
    }
    std::string utf8;
    utf8Append(utf8, cp);
    composer_.handleText(utf8);
    invalidateIfNeeded();
}

void App::Window::updateViewport() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT dpi = GetDpiForWindow(hwnd_);
    viewportW_ = MulDiv(rc.right - rc.left, 96, static_cast<int>(dpi));
    viewportH_ = MulDiv(rc.bottom - rc.top, 96, static_cast<int>(dpi));
    composer_.setViewport(viewportW_, viewportH_);
}

void App::Window::invalidateIfNeeded() {
    if (hwnd_ && composer_.needsRepaint()) InvalidateRect(hwnd_, nullptr, FALSE);
    updateCursor();
    if (hwnd_) scheduleCoroutineTimer();   // input may start a wait, such as a tooltip's
}

// WM_SETCURSOR only comes when the mouse moves and the window is not capturing
// it, so a pointer that changes on a press or a recomposition is set here.
void App::Window::updateCursor() {
    if (!hwnd_) return;
    const Cursor c = composer_.cursor();
    if (c == shownCursor_) return;
    shownCursor_ = c;
    if (trackingMouse_ || GetCapture() == hwnd_)
        SetCursor(cursorHandle(c, GetDpiForWindow(hwnd_)));
}

int App::Window::toDipX(int px) const {
    const UINT dpi = GetDpiForWindow(hwnd_);
    return MulDiv(px, 96, static_cast<int>(dpi));
}

int App::Window::toDipY(int py) const {
    const UINT dpi = GetDpiForWindow(hwnd_);
    return MulDiv(py, 96, static_cast<int>(dpi));
}

App::App(AppOptions options, Composer::RootFn root)
    : window_(std::make_unique<Window>(std::move(options), std::move(root))) {}
App::~App() = default;

int App::run() {
    return window_->run();
}
void App::post(std::function<void()> fn) {
    window_->composer_.post(std::move(fn));
}
void* App::nativeWindow() const {
    return window_->hwnd_;
}
Composer& App::composer() {
    return window_->composer_;
}
Canvas& App::canvas() {
    return *window_->canvas_;
}

} // namespace v1
} // namespace miune
