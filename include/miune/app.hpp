// Miune — App: a window that shows a composition, with its input and frame loop.
//
// The App owns a Composer and drives it like Compose drives a composition:
// state writes mark the composition dirty; the next paint runs recompose ->
// layout -> draw. When nothing changed, no repaint happens at all, so an idle
// window costs zero GPU work.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"

namespace miune { inline namespace v1 {

struct AppConfig {
    std::string title = "Miune";
    int width = 960;      // logical DIPs
    int height = 640;     // logical DIPs
    Composer::RootFn root;                            // the root section
    // How startSectionCoroutine's delay()/withFrameMillis() are driven:
    //   0  = automatic: the window wakes up when the next coroutine is due (at
    //        display-like rate for frame waiters), and not at all without one
    //   >0 = fixed tick: coroutines only advance every timerIntervalMs
    int timerIntervalMs = 0;
    Backend backend = Backend::Vulkan;
    // Runtime error reporting (coroutine/section/click-handler exceptions,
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
    // argument is the "main window" section: a function name, a lambda, a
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
    // CrossThreadState is simpler and has no such limits.
    void post(std::function<void()> fn);

    // The system's own handle, an HWND on Windows, a wl_surface* on Linux; null while there is no window.
    void* nativeWindow() const;
    Composer& composer();
    Canvas& canvas();

private:
    struct Window;   // one source file for each window system defines it
    std::unique_ptr<Window> window_;
};

} // namespace v1
} // namespace miune
