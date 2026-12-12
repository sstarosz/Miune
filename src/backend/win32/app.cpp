#include "miune/backend/win32/app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <windowsx.h>

#ifdef MIUNE_HAS_VULKAN
#include "miune/backend/vulkan/vulkan_canvas.hpp"
#endif
#include "miune/core/utf8.hpp"

namespace miune { inline namespace v1 {

namespace {
constexpr wchar_t kClassName[] = L"MiuneWindow";
constexpr UINT_PTR kTickTimer = 1;     // fixed tick (AppConfig::timerIntervalMs)
constexpr UINT_PTR kEffectTimer = 2;   // one-shot: the next effect is due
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

// The held modifier keys as Key::Mods. AltGr is Ctrl+Alt on Windows; it is
// reported as ModAlt too, so handlers can tell a Ctrl shortcut from AltGr
// character input (e.g. the Polish ą = AltGr+a must NOT become Ctrl+A
// select-all).
int heldModifiers() {
    return ((GetKeyState(VK_SHIFT) & 0x8000) ? Key::ModShift : 0) |
           ((GetKeyState(VK_CONTROL) & 0x8000) ? Key::ModCtrl : 0) |
           ((GetKeyState(VK_MENU) & 0x8000) ? Key::ModAlt : 0);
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
} // namespace

App::App(AppConfig cfg) : cfg_(std::move(cfg)), composer_(cfg_.root) {
    if (cfg_.onError) composer_.setErrorHandler(std::move(cfg_.onError));
    // The selected GPU backend provides both rendering and text measurement.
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

App::~App() {
    if (hwnd_) DestroyWindow(hwnd_);
}

int App::run() {
    // Per-monitor DPI awareness (best effort; ignored on older systems).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HINSTANCE hInst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::wndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = nullptr;   // D2D paints; avoid flicker
    wc.lpszClassName = kClassName;
    // An earlier App in this process has already registered the class.
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        std::fprintf(stderr, "RegisterClassExW failed: %lu\n", GetLastError());
        return 1;
    }

    const UINT dpi = GetDpiForSystem();
    const int widthPx = MulDiv(cfg_.width, static_cast<int>(dpi), 96);
    const int heightPx = MulDiv(cfg_.height, static_cast<int>(dpi), 96);

    const std::wstring title = utf8ToWide(cfg_.title);
    hwnd_ = CreateWindowExW(0, kClassName, title.c_str(),
                            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                            widthPx, heightPx, nullptr, nullptr, hInst, this);
    if (!hwnd_) {
        std::fprintf(stderr, "CreateWindowExW failed: %lu\n", GetLastError());
        return 1;
    }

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

LRESULT CALLBACK App::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<App*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handleMessage(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCREATE:
            hwnd_ = hwnd;
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_CREATE:
            hwnd_ = hwnd;
            canvas_->init(hwnd);
            updateViewport();
            composer_.setPostWake([hwnd] { PostMessageW(hwnd, kPostedMessage, 0, 0); });
            return 0;
        case WM_SIZE:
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
        case WM_ERASEBKGND:
            return 1;   // D2D owns the pixels; skip GDI erasing (no flicker)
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
            composer_.runEffects(static_cast<long long>(GetTickCount64()));
            invalidateIfNeeded();
            scheduleEffectTimer();
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {   // SYS: with Alt held, or F10
            const bool repeat = (lp & (1 << 30)) != 0;
            const bool used =
                composer_.handleKeyDown(static_cast<int>(wp), heldModifiers(),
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

void App::onPaint() {
    composer_.runPosted();
    if (!hwnd_) return;   // a posted function closed it
    PAINTSTRUCT ps{};
    BeginPaint(hwnd_, &ps);
    // A recreated render target starts blank: the next frame MUST repaint
    // everything, ignoring any partial dirty region.
    const bool canvasRecreated = !canvas_->ok();
    if (!canvas_->ok()) canvas_->init(hwnd_);
    composer_.runEffects(static_cast<long long>(GetTickCount64()));
    const bool canvasOk = canvas_->ok();
    if (composer_.update() || canvasRecreated) {
        canvas_->beginFrame();
        Rect dirty;
        // MIUNE_FULL_PAINT=1 forces a full redraw every frame (debugging the
        // dirty-region path).
        const bool fullPaint =
            GetEnvironmentVariableA("MIUNE_FULL_PAINT", nullptr, 0) > 0;
        if (!fullPaint && !canvasRecreated && composer_.takeDirtyRegion(dirty)) {
            // Dirty-region invalidation: clip the redraw to the damaged area
            // and keep the rest of the render target's previous content
            // (only the changed widgets are re-rendered).
            // Grown to whole pixels: a widget that ends within one has drawn on
            // all of it.
            const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.f;
            const float x = std::floor(static_cast<float>(dirty.x) * scale);
            const float y = std::floor(static_cast<float>(dirty.y) * scale);
            const RectF damage{
                x / scale, y / scale,
                (std::ceil(static_cast<float>(dirty.right()) * scale) - x) / scale,
                (std::ceil(static_cast<float>(dirty.bottom()) * scale) - y) / scale};
            canvas_->pushClip(damage);
            canvas_->fillRect(damage, Colors::background);
            composer_.draw(*canvas_);
            canvas_->popClip();
        } else {
            // Full repaint (unknown damage, resize, or a fresh canvas).
            canvas_->fillRect(Rect{0, 0, viewportW_, viewportH_},
                             Colors::background);
            composer_.draw(*canvas_);
        }
        canvas_->endFrame();
        // The device was lost during this frame: paint again on a new one.
        if (canvasOk && !canvas_->ok()) InvalidateRect(hwnd_, nullptr, FALSE);
    }
    EndPaint(hwnd_, &ps);
    scheduleEffectTimer();   // composition may have launched or cancelled effects
}

// Arms a one-shot timer for the moment the next effect is due, so effects run
// without input or a fixed tick. With nothing pending no timer exists and the
// window stays idle.
void App::scheduleEffectTimer() {
    if (cfg_.timerIntervalMs > 0) return;   // the fixed tick drives effects
    const long long due = composer_.nextEffectDeadlineMs();
    if (due < 0) {
        KillTimer(hwnd_, kEffectTimer);
        return;
    }
    const long long wait = due - static_cast<long long>(GetTickCount64());
    SetTimer(hwnd_, kEffectTimer,
             static_cast<UINT>(std::clamp<long long>(wait, USER_TIMER_MINIMUM,
                                                     USER_TIMER_MAXIMUM)),
             nullptr);
}

void App::onMouse(UINT msg, int px, int py) {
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
    const int mods = heldModifiers();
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

void App::onChar(WPARAM wp) {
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

void App::updateViewport() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT dpi = GetDpiForWindow(hwnd_);
    viewportW_ = MulDiv(rc.right - rc.left, 96, static_cast<int>(dpi));
    viewportH_ = MulDiv(rc.bottom - rc.top, 96, static_cast<int>(dpi));
    composer_.setViewport(viewportW_, viewportH_);
}

void App::invalidateIfNeeded() {
    if (hwnd_ && composer_.needsRepaint()) InvalidateRect(hwnd_, nullptr, FALSE);
}

int App::toDipX(int px) const {
    const UINT dpi = GetDpiForWindow(hwnd_);
    return MulDiv(px, 96, static_cast<int>(dpi));
}

int App::toDipY(int py) const {
    const UINT dpi = GetDpiForWindow(hwnd_);
    return MulDiv(py, 96, static_cast<int>(dpi));
}

} // namespace v1
} // namespace miune