// Miune — App: a window that shows a composition, with its input and frame loop.
//
// The App owns a Composer and drives it like Compose drives a composition:
// state writes mark the composition dirty; the next paint runs recompose ->
// layout -> draw. When nothing changed, no repaint happens at all, so an idle
// window costs zero GPU work.
#pragma once

#include <concepts>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"

namespace miune { inline namespace v1 {

// What draws the window.
enum class Backend {
    Vulkan, // without it, App on Windows falls back to Direct2D and reports it
    D2D,    // Direct2D (Windows only)
};

struct AppOptions {
    std::string title = "Miune";
    int width = 960; // of the content, in DIPs
    int height = 640;
    // What the window starts with; windowTheme() switches it. On Linux, the system
    // counts as light.
    WindowTheme theme = Theme::System();
    Backend backend = Backend::Vulkan;
    // 0: coroutines run when they are due. More: only every so many milliseconds.
    int timerIntervalMs = 0;
    // Told about an exception in the app's code or a failing backend. Without
    // it, they are printed to stderr.
    Composer::ErrorHandler onError;
};

// A window that shows a screen, a function that returns an Element:
//
//   int main() {
//       return App({.title = "Hello", .width = 640, .height = 480}, MainScreen).run();
//   }
//
// A screen that takes arguments goes in with them: elementRoot(MainScreen, speed).
class App {
public:
    App(AppOptions options, Composer::RootFn root);
    template <typename Screen>
        requires(!std::convertible_to<Screen, Composer::RootFn>)
    App(AppOptions options, Screen&& screen)
        : App(std::move(options), elementRoot(std::forward<Screen>(screen))) {}
    ~App();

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
