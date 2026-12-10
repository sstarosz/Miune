// Miune: tests for the Win32 host loop. Opens a real window and drives it with
// posted messages only: no timer is configured and no mouse input is sent,
// because either one would hide a missing repaint request.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "miune/backend/win32/app.hpp"
#include "miune/miune.hpp"

using namespace miune;

namespace {

std::atomic<int> g_shown{-1};    // the counter value last composed
std::atomic<int> g_delays{0};    // delay() resumptions
std::atomic<int> g_frames{0};    // withFrameMillis() resumptions
std::atomic<int> g_maxItem{-1};  // last list item composed so far

Element EffectSection() {
    LaunchedEffect([]() -> Effect {
        while (true) { co_await delay(20); ++g_delays; }
    });
    LaunchedEffect([]() -> Effect {
        while (true) { co_await withFrameMillis(); ++g_frames; }
    });
    return Text("effects running");
}

Element Screen() {
    auto count = rememberState(0);
    g_shown = count.get();
    return Column(
        Modifier{}.padding(16),
        Button("+1", Modifier{}.clickable([count]() mutable { count = count + 1; })),
        Text(std::to_string(count.get())),
        LazyColumn(Modifier{}.fillMaxWidth().height(60), 1000, 20, [](int i) -> Element {
            if (i > g_maxItem) g_maxItem = i;
            return Text(std::to_string(i));
        }),
        If(count.get() >= 2, EffectSection));   // no effect exists before that
}

template <typename F>
bool waitFor(F cond) {
    for (int i = 0; i < 500; ++i) {
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

int g_failed = 0;
void report(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failed;
}

// Posts wheel messages over the list (the mouse itself is not moved).
void postWheel(HWND hwnd, int delta, int times) {
    const int dpi = static_cast<int>(GetDpiForWindow(hwnd));
    POINT pt{MulDiv(100, dpi, 96), MulDiv(100, dpi, 96)};
    ClientToScreen(hwnd, &pt);
    for (int i = 0; i < times; ++i) {
        PostMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), MAKELPARAM(pt.x, pt.y));
    }
}

void drive(HWND hwnd) {
    // This thread started before the App made the process DPI-aware; without
    // this, Windows would scale the coordinates it sees.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const int firstMax = g_maxItem;
    postWheel(hwnd, -30, 40);   // a touchpad: quarter notches, 480 DIPs in all
    report(waitFor([=] { return g_maxItem >= firstMax + 15; }),
           "wheel deltas below one notch scroll");

    // Another monitor's scale: the window takes the rect Windows suggests.
    RECT suggested{80, 90, 80 + 500, 90 + 400};
    // (Sent, not posted: Windows refuses to post it, it carries a pointer.)
    SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(144, 144),
                 reinterpret_cast<LPARAM>(&suggested));
    report(waitFor([=] {
               RECT r{};
               return GetWindowRect(hwnd, &r) && EqualRect(&r, &suggested);
           }),
           "WM_DPICHANGED applies the suggested window rect");

    PostMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    report(waitFor([] { return g_shown == 1; }), "a key press repaints the window");

    PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    report(waitFor([] { return g_delays >= 5; }), "delay() runs without a fixed timer");
    report(waitFor([] { return g_frames >= 5; }),
           "withFrameMillis() runs without a fixed timer");
}

} // namespace

// Runs one window and closes it the way the title bar's X does. (That message
// has a non-zero wParam, which must not end up as the exit code.)
int runApp(bool full) {
    g_shown = -1;
    App app(Modifier{}.title("Miune app test").size(320, 260), Screen);
    std::thread driver([&app, full] {
        if (waitFor([] { return g_shown == 0; })) {
            if (full) drive(app.hwnd());
        } else {
            report(false, "the window paints its first frame");
        }
        PostMessageW(app.hwnd(), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    const int code = app.run();
    driver.join();
    return code;
}

int main() {
    report(runApp(true) == 0, "closing the window exits with code 0");
    const int before = g_failed;
    const int code = runApp(false);   // reports if it never paints
    report(code == 0 && g_failed == before, "a second App runs in the same process");
    return g_failed == 0 ? 0 : 1;
}
