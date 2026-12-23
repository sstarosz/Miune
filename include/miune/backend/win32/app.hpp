// Miune — Win32 host: window, message pump, input, and frame loop.
//
// The host owns a Composer and drives it like Compose drives a composition:
// state writes mark the composition dirty; the next WM_PAINT runs
// recompose -> layout -> draw. When nothing changed, no repaint happens at
// all, so an idle window costs zero GPU work.
#pragma once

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

#include <functional>
#include <memory>
#include <string>

#include "miune/backend/win32/d2d_canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"

namespace miune { inline namespace v1 {

struct AppConfig {
    std::string title = "Miune";
    int width = 960;      // logical DIPs
    int height = 640;     // logical DIPs
    Composer::RootFn root;                            // the root composable
    // How LaunchedEffect's delay()/withFrameMillis() are driven:
    //   0  = automatic: the window wakes up when the next effect is due (at
    //        display-like rate for frame waiters), and not at all without one
    //   >0 = fixed tick: effects only advance every timerIntervalMs
    int timerIntervalMs = 0;
    Backend backend = Backend::Vulkan;
    // Runtime error reporting (effect/composable/click-handler exceptions,
    // backend failures). Default: printed to stderr.
    Composer::ErrorHandler onError;
};

namespace detail {
// Builds an AppConfig from a Modifier (title/size/timer/backend) + an adapted root.
inline AppConfig configFromModifier(const Modifier& m, Composer::RootFn root) {
    AppConfig cfg;
    cfg.title = m.title_;
    if (m.size_) {
        cfg.width = m.size_->w;
        cfg.height = m.size_->h;
    }
    cfg.root = std::move(root);
    cfg.timerIntervalMs = m.timerIntervalMs_;
    cfg.backend = m.backend_;
    return cfg;
}
} // namespace detail

class App {
public:
    explicit App(AppConfig cfg);
    ~App();

    // DSL form — the window config lives on a Modifier and the second
    // argument is the "main window" composable: a function name, a lambda, a
    // pre-built Element, or an already-adapted RootFn.
    //
    //   return App(Modifier{}.title("Hello").size(640, 480)
    //                        .timerIntervalMs(50), MainScreen).run();
    //
    // The low-level App(AppConfig) form remains available for host-loop work.
    App(Modifier cfg, Composer::RootFn root)
        : App(detail::configFromModifier(cfg, std::move(root))) {}
    template <typename F>
    App(Modifier cfg, F&& root) : App(cfg, elementRoot(std::forward<F>(root))) {}

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Message loop; returns the exit code (0 when the window closes). What the
    // screen keeps is destroyed when the window closes, before run() returns.
    int run();

    // Has the UI thread call fn soon, in the order posted, and wakes the window
    // for it. Any thread may call this at any time, also before run(), but only
    // while the App exists: join your threads before it goes. Functions still
    // waiting when the window closes are dropped. To publish a value, a
    // SharedState is simpler and has no such limits.
    void post(std::function<void()> fn) { composer_.post(std::move(fn)); }

    HWND hwnd() const { return hwnd_; }
    Composer& composer() { return composer_; }
    Canvas& canvas() { return *canvas_; }

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void startCanvas();
    void onPaint();
    void onMouse(UINT msg, int px, int py);
    void onChar(WPARAM wp);
    void updateViewport();
    void invalidateIfNeeded();
    void updateCursor();   // shows Composer::cursor() when it changed
    void scheduleEffectTimer();

    int toDipX(int px) const;
    int toDipY(int py) const;

    AppConfig cfg_;
    HWND hwnd_ = nullptr;
    std::unique_ptr<Canvas> canvas_;
    Composer composer_;
    bool trackingMouse_ = false;
    int heldButtons_ = 0;   // PointerButton bits; the mouse is captured while any is
    Cursor shownCursor_ = Cursor::Default;
    WCHAR pendingHighSurrogate_ = 0;   // first half of an in-flight UTF-16 pair
    int viewportW_ = 0;
    int viewportH_ = 0;
};

} // namespace v1
} // namespace miune