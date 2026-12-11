// Miune: tests for the Win32 host loop. Opens a real window and drives it with
// posted messages only: no timer is configured, and the first windows get no
// mouse input, because either one would hide a missing repaint request.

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
    // (At least: the window has the focus, so a key held by the user counts too.)
    report(waitFor([] { return g_shown >= 1; }), "a key press repaints the window");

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

// Mouse messages reach pointerInput: every button, drags, and a lost capture.
std::atomic<int> g_presses{0}, g_rightDrags{0}, g_releases{0}, g_cancels{0};
std::atomic<int> g_clicks{0};   // PointerEvent::clicks of the last Click
std::atomic<int> g_drawn{-1};   // the drag distance last painted

Element PointerScreen() {
    auto drag = rememberState(0);
    auto from = rememberState(0);
    return DrawArea(
        Modifier{}.fillMaxWidth().fillMaxHeight().pointerInput(
            [drag, from](const PointerEvent& e) mutable {
                const int x = static_cast<int>(e.x);
                if (e.type == PointerEventType::Press) {
                    from = x;
                    ++g_presses;
                }
                if (e.type == PointerEventType::Drag && e.button == PointerButton::Right)
                    ++g_rightDrags;
                // Measured at the release: the real mouse may add moves.
                if (e.type == PointerEventType::Release) {
                    drag = x - from;
                    ++g_releases;
                }
                if (e.type == PointerEventType::Click) g_clicks = e.clicks;
                if (e.type == PointerEventType::Cancel) ++g_cancels;
            }),
        [drag](DrawScope&) { g_drawn = drag; });
}

void pointerTests() {
    App app(Modifier{}.title("Miune pointer test").size(320, 260), PointerScreen);
    std::thread driver([&app] {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (waitFor([] { return g_drawn == 0; })) {
            const HWND hwnd = app.hwnd();
            const int dpi = static_cast<int>(GetDpiForWindow(hwnd));
            const auto post = [&](UINT msg, int x, int y) {
                PostMessageW(hwnd, msg, 0,
                             MAKELPARAM(MulDiv(x, dpi, 96), MulDiv(y, dpi, 96)));
            };
            post(WM_RBUTTONDOWN, 50, 50);
            post(WM_MOUSEMOVE, 90, 50);
            post(WM_RBUTTONUP, 90, 50);
            report(waitFor([] { return g_releases == 1 && g_drawn == 40; }) &&
                       g_presses == 1 && g_rightDrags >= 1,
                   "a right-button drag arrives in DIPs and repaints");
            post(WM_LBUTTONDOWN, 50, 50);
            report(waitFor([] { return g_presses == 2; }), "a left press arrives");
            SendMessageW(hwnd, WM_CANCELMODE, 0, 0);   // what a dialog does
            report(waitFor([] { return g_cancels == 1; }),
                   "losing the mouse capture cancels the press");
            post(WM_MBUTTONDOWN, 50, 50);
            post(WM_MBUTTONUP, 50, 50);
            report(waitFor([] { return g_releases == 2; }) && g_cancels == 1,
                   "releasing the last button is not a cancel");
            for (int i = 0; i < 2; ++i) {
                post(WM_LBUTTONDOWN, 70, 70);
                post(WM_LBUTTONUP, 70, 70);
            }
            report(waitFor([] { return g_clicks == 2; }), "a double click is counted");
        } else {
            report(false, "the pointer window paints its first frame");
        }
        PostMessageW(app.hwnd(), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    app.run();
    driver.join();
}

int main() {
    report(runApp(true) == 0, "closing the window exits with code 0");
    const int before = g_failed;
    const int code = runApp(false);   // reports if it never paints
    report(code == 0 && g_failed == before, "a second App runs in the same process");
    pointerTests();
    return g_failed == 0 ? 0 : 1;
}
