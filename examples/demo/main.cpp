// Miune — interactive demo (expression-tree DSL).
//
// The whole UI lives in demo_ui.hpp so the SAME code can be driven headlessly
// by tests (tests/dark_crash_tests.cpp); this file only owns the window host.
// Everything is composition-driven, like Compose: animations and periodic
// work live inside the sections as LaunchedEffect coroutines — `delay()` is
// the timer equivalent, `withFrameMillis()` the per-frame one (see
// ProgressCard / FramePulse). The window wakes up by itself when one of them
// is due; no state is shared with the window loop.
//
// The theme wraps the app root exactly like Compose's MaterialTheme { }:
// MiuneApp establishes it with WithTheme(theme, ...) and MainScreen below it
// just reads currentTheme(). The dark-mode toggle flips the theme for the
// whole screen.

#include <cstring>

#include "demo_ui.hpp"

#include "miune/backend/win32/app.hpp"

using namespace miune;

int main(int argc, char** argv) {
    // --vulkan runs the Vulkan backend instead of Direct2D.
    Backend backend = Backend::D2D;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--vulkan") == 0) backend = Backend::Vulkan;
    }
    return App(
        Modifier{}.title("Miune — Declarative UI for C++")
                  .size(860, 1140)
                  .backend(backend),
        MiuneApp
    ).run();
}
