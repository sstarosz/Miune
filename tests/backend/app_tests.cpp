// Miune: tests for the Win32 host loop. Opens a real window and drives it with
// posted messages only: no timer is configured, and the first windows get no
// mouse input, because either one would hide a missing repaint request.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>

#include "miune/app.hpp"
#include "miune/backend/win32/d2d_canvas.hpp"
#include "miune/miune.hpp"

#include <dwmapi.h>

using namespace miune;

namespace {

HWND windowOf(const App& app) {
    return static_cast<HWND>(app.nativeWindow());
}

std::atomic<int> g_shown{-1};    // the counter value last composed
std::atomic<int> g_delays{0};    // delay() resumptions
std::atomic<int> g_frames{0};    // withFrameMillis() resumptions
std::atomic<int> g_maxItem{-1};  // last list item composed so far

Element CoroutineSection() {
    startSectionCoroutine([]() -> SectionCoroutine {
        while (true) { co_await delay(20); ++g_delays; }
    });
    startSectionCoroutine([]() -> SectionCoroutine {
        while (true) { co_await withFrameMillis(); ++g_frames; }
    });
    return Text("coroutines running");
}

// Notes when the screen's kept object is destroyed.
bool g_keptIsGone = false;
struct Kept {
    Kept() = default;
    Kept(const Kept&) = delete;
    Kept& operator=(const Kept&) = delete;
    ~Kept() { g_keptIsGone = true; }
};

Element Screen() {
    keep<Kept>();
    auto count = watch(0);
    g_shown = count.value();
    return Column(
        Modifier{}.padding(16),
        Button("+1", Modifier{}.clickable([count]() mutable { count = count + 1; })),
        Text(std::to_string(count.value())),
        LazyColumn(1000, 20, Modifier{}.fillMaxWidth().height(60), [](int i) -> Element {
            if (i > g_maxItem) g_maxItem = i;
            return Text(std::to_string(i));
        }),
        If(count.value() >= 2, CoroutineSection));   // no coroutine exists before that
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

    RECT content{};
    GetClientRect(hwnd, &content);
    const int dpi = static_cast<int>(GetDpiForSystem());
    report(content.right == MulDiv(320, dpi, 96) && content.bottom == MulDiv(260, dpi, 96),
           "the width and the height are those of the content");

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
    g_keptIsGone = false;
    App app({.title = "Miune app test", .width = 320, .height = 260}, Screen);
    std::thread driver([&app, full] {
        if (waitFor([] { return g_shown == 0; })) {
            if (full) drive(windowOf(app));
        } else {
            report(false, "the window paints its first frame");
        }
        PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    const int code = app.run();
    // The App itself is still alive here.
    report(g_keptIsGone, "what the screen keeps is destroyed before run() returns");
    driver.join();
    return code;
}

// Mouse messages reach pointerInput: every button, drags, and a lost capture.
std::atomic<int> g_presses{0}, g_rightDrags{0}, g_releases{0}, g_cancels{0};
std::atomic<int> g_clicks{0};   // PointerEvent::clicks of the last Click
std::atomic<int> g_drawn{-1};   // the drag distance last painted

Element PointerScreen() {
    auto drag = watch(0);
    auto from = watch(0);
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
    App app({.title = "Miune pointer test", .width = 320, .height = 260}, PointerScreen);
    std::thread driver([&app] {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (waitFor([] { return g_drawn == 0; })) {
            const HWND hwnd = windowOf(app);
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
        PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    app.run();
    driver.join();
}

// Other threads reach the window, and one that never pauses does not stop it
// from doing anything else.
std::atomic<int> g_painted{0};       // paints of the shared value
std::atomic<long long> g_value{-1};  // the last one painted
std::atomic<int> g_ticks{0}, g_tabs{0};

void threadTests() {
    const CrossThreadState<long long> value(0);
    App app({.title = "Miune thread test", .width = 320, .height = 260},
            elementRoot([value]() -> Element {
                startSectionCoroutine([]() -> SectionCoroutine {
                    while (true) { co_await delay(20); ++g_ticks; }
                });
                return Column(
                    Modifier{}.fillMaxWidth().fillMaxHeight(),
                    Button("click", Modifier{}.clickable([] { ++g_tabs; })),
                    DrawArea(Modifier{}.size(100, 50), [value](DrawScope&) {
                        g_value = value.copy();
                        ++g_painted;
                    }));
            }));

    const DWORD uiThread = GetCurrentThreadId();
    std::atomic<DWORD> early{0}, late{0};
    app.post([&] { early = GetCurrentThreadId(); });   // before there is a window

    std::atomic<bool> stop{false};
    std::thread flood([&] {
        while (g_painted == 0 && !stop) std::this_thread::yield();
        while (!stop) value.update([](long long& v) { ++v; });
    });
    std::thread driver([&] {
        if (waitFor([] { return g_painted > 0; })) {
            report(early == uiThread, "a function posted before run() runs on the UI thread");
            app.post([&] { late = GetCurrentThreadId(); });
            report(waitFor([&] { return late == uiThread; }),
                   "a function posted from another thread runs on the UI thread");
            const int painted = g_painted, ticks = g_ticks;
            report(waitFor([=] { return g_painted >= painted + 20; }),
                   "a busy thread leaves room to paint");
            report(waitFor([=] { return g_ticks >= ticks + 10; }),
                   "a busy thread leaves room for coroutines");
            PostMessageW(windowOf(app), WM_KEYDOWN, VK_TAB, 0);
            PostMessageW(windowOf(app), WM_KEYDOWN, VK_RETURN, 0);
            report(waitFor([] { return g_tabs >= 1; }), "a busy thread leaves room for input");
            stop = true;
            flood.join();
            report(waitFor([&] { return g_value == value.copy(); }),
                   "the last value written is the one shown");
            // Asleep by now: only the write can wake the window.
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            value = -5;
            report(waitFor([] { return g_value == -5; }), "a write wakes an idle window");
        } else {
            report(false, "the thread window paints its first frame");
            stop = true;
            flood.join();
        }
        PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    app.run();
    driver.join();
    app.post([] {});   // the window is gone; nothing happens
    value = 1;
}

// Key messages reach shortcuts and text fields: the letter a key types, Alt
// keys, the characters of a used key, and Escape.
std::atomic<int> g_kHits{0}, g_f2Hits{0}, g_f10Hits{0};
std::mutex g_fieldMutex;
std::string g_field;   // the text field's text, as last composed

std::string fieldText() {
    std::lock_guard<std::mutex> lock(g_fieldMutex);
    return g_field;
}

// Reads it as another program does.
std::wstring textOnClipboard() {
    std::wstring text;
    if (OpenClipboard(nullptr)) {
        if (HANDLE memory = GetClipboardData(CF_UNICODETEXT)) {
            text = static_cast<const wchar_t*>(GlobalLock(memory));
            GlobalUnlock(memory);
        }
        CloseClipboard();
    }
    return text;
}

void clipboardTests(App& app) {
    app.post([] { copyToClipboard("Gda\u0144sk \U0001F6A2\nHel"); });
    report(waitFor([] { return textOnClipboard() == L"Gda\u0144sk \U0001F6A2\r\nHel"; }),
           "a copied text is on the clipboard of Windows");
    std::atomic<bool> pasted{false};
    app.post([&pasted] { pasted = clipboardText() == "Gda\u0144sk \U0001F6A2\nHel"; });
    report(waitFor([&pasted] { return pasted.load(); }), "and comes back with its line ends");
}

void keyTests() {
    const State<std::string> text = State(std::string("-"));
    App app({.title = "Miune key test", .width = 320, .height = 260},
            elementRoot([text]() -> Element {
                {
                    std::lock_guard<std::mutex> lock(g_fieldMutex);
                    g_field = text.value();
                }
                return Column(Modifier{}
                                  .fillMaxWidth()
                                  .fillMaxHeight()
                                  .shortcut(Char{'k'}, [] { ++g_kHits; })
                                  .shortcut(Key::F2, [] { ++g_f2Hits; })
                                  .shortcut(Key::F10, [] { ++g_f10Hits; }),
                              TextField(text, Modifier{}.width(200)));
            }));
    std::thread driver([&] {
        if (waitFor([] { return fieldText() == "-"; })) {
            const HWND hwnd = windowOf(app);
            // (The window's message loop makes the WM_CHAR itself.)
            PostMessageW(hwnd, WM_KEYDOWN, 'K', 0);
            report(waitFor([] { return g_kHits == 1; }),
                   "a letter key reaches its character shortcut");
            PostMessageW(hwnd, WM_SYSKEYDOWN, VK_F10, 0);
            report(waitFor([] { return g_f10Hits == 1; }), "F10 reaches its shortcut");
            PostMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
            PostMessageW(hwnd, WM_KEYDOWN, VK_END, 0);
            PostMessageW(hwnd, WM_KEYDOWN, 'K', 0);
            report(waitFor([] { return fieldText() == "-k"; }) && g_kHits == 1,
                   "a focused text field types the letter of a shortcut");
            // Posted from the UI thread, so all three wait in the queue at
            // once, as a WM_CHAR waits behind its key. F2 is used, so the 'z'
            // behind it goes; the 'x' behind an unused key stays.
            app.post([hwnd] {
                PostMessageW(hwnd, WM_KEYDOWN, VK_F2, 0);
                PostMessageW(hwnd, WM_CHAR, 'z', 0);
                PostMessageW(hwnd, WM_KEYDOWN, 'X', 0);
            });
            report(waitFor([] { return fieldText() == "-kx"; }) && g_f2Hits == 1,
                   "the characters of a used key are dropped");
            clipboardTests(app);
            PostMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            report(IsWindow(hwnd) != FALSE, "Escape in a focused field keeps the window");
            PostMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
            report(waitFor([hwnd] { return !IsWindow(hwnd); }),
                   "Escape with nothing focused closes the window");
        } else {
            report(false, "the key window paints its first frame");
            PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
        }
    });
    app.run();
    driver.join();
}

// Vulkan draws by default. Where it cannot, the window opens all the same,
// drawn with Direct2D, and the App says so once.
void backendTests() {
    for (const Backend backend : {AppOptions{}.backend, Backend::D2D}) {
        g_shown = -1;
        int reports = 0;
        App app({.title = "Miune backend test",
                 .width = 320,
                 .height = 260,
                 .backend = backend,
                 .onError = [&reports](const std::string&) { ++reports; }},
                Screen);
        bool direct2d = false;
        bool started = false;
        std::thread driver([&] {
            if (waitFor([] { return g_shown == 0; })) {
                app.post([&] {
                    direct2d = dynamic_cast<D2DCanvas*>(&app.canvas()) != nullptr;
                    started = app.canvas().ok();
                    DestroyWindow(windowOf(app));
                });
            } else {
                report(false, "the backend window paints its first frame");
                PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
            }
        });
        app.run();
        driver.join();
        report(started, "the window has a working canvas");
        if (backend == Backend::D2D) {
            report(direct2d && reports == 0, "Direct2D draws when it is asked for");
        } else {
            std::printf("(this machine draws with %s)\n", direct2d ? "Direct2D" : "Vulkan");
            report(reports == (direct2d ? 1 : 0), "drawing without Vulkan is reported once");
        }
    }
}

// The title bar is dark while the theme is. Whether Windows itself uses dark
// colors depends on the machine, so the test says it to the composer.
void themeTests() {
    g_shown = -1;
    App app({.title = "Miune theme test", .width = 320, .height = 260, .theme = Theme::System()},
            Screen);
    std::atomic<int> done{0};
    const auto titleBarIs = [&app](bool dark) {
        BOOL value = FALSE;
        const HRESULT known = DwmGetWindowAttribute(windowOf(app), DWMWA_USE_IMMERSIVE_DARK_MODE,
                                                    &value, sizeof(value));
        return FAILED(known) || (value != FALSE) == dark;
    };
    std::thread driver([&] {
        if (waitFor([] { return g_shown == 0; })) {
            for (const bool dark : {true, false}) {
                app.post([&app, &done, dark] {
                    app.composer().setSystemIsDark(dark);
                    ++done;
                });
                const int posted = dark ? 1 : 2;
                report(waitFor([&] { return done == posted && titleBarIs(dark); }),
                       dark ? "a dark theme has a dark title bar" : "a light one has a light one");
            }
        } else {
            report(false, "the theme window paints its first frame");
        }
        PostMessageW(windowOf(app), WM_SYSCOMMAND, SC_CLOSE, 0);
    });
    app.run();
    driver.join();
    report(app.composer().background() == Theme::Light().background,
           "the window shows the theme for a light system");
}

// Transforms that flatten everything or are not numbers draw nothing; they
// must not cost Direct2D its render target, which would repaint forever.
void degenerateTransforms() {
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, nullptr,
                                nullptr, GetModuleHandleW(nullptr), nullptr);
    D2DCanvas d2d;
    if (!hwnd || !d2d.init(hwnd)) {
        report(false, "a Direct2D canvas on a hidden window");
        return;
    }
    const Bitmap img(1, 1, {255, 0, 0, 255});
    const Mesh mesh = Mesh::polygon({{0, 0}, {10, 0}, {0, 10}});
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    bool ok = true;
    for (const Affine2D& m :
         {Affine2D::scale(2.f), Affine2D::scale(0.f), Affine2D::scale(1.f, 0.f),
          Affine2D::scale(1e-20f), Affine2D::scale(1e20f), Affine2D::scale(nan),
          Affine2D::translate(nan, 0.f), Affine2D::scale(inf)}) {
        Canvas& cv = d2d;
        cv.beginFrame();
        cv.pushTransform(m);
        cv.pushClip(Rect{0, 0, 50, 50});
        cv.fillRect(Rect{0, 0, 10, 10}, Colors::primary);
        cv.strokeRoundedRect(Rect{0, 0, 10, 10}, 2.f, 1.f, Colors::primary);
        cv.drawText("text", Font{}, Colors::text, 0, 0);
        cv.drawImage(img, Rect{0, 0, 10, 10}, 30.f);
        cv.drawPolyline({{0.f, 0.f}, {10.f, 10.f}}, Colors::text, 1.f);
        cv.drawPolyline({{0, 0}, {10, 10}, {20, 0}}, Colors::text,
                        {.width = 2, .dash = {3, 2}, .cap = StrokeCap::Round});
        cv.drawPolyline({{5, 5}}, Colors::text, {.cap = StrokeCap::Square});
        cv.strokePolygon({{nan, 0}, {10, inf}}, Colors::text, {});
        cv.strokeArc({5, 5}, 4, 0, 90, Colors::text, {});
        cv.fillPolygon({{0, 0}, {10, 0}, {0, 10}}, Colors::text);
        cv.drawMesh(mesh, Colors::text);
        cv.popClip();
        cv.popTransform();
        cv.endFrame();
        if (!cv.ok()) {
            std::printf("    lost with scale %g, x %g\n", m.a, m.tx);
            ok = false;
            d2d.init(hwnd);
        }
    }
    report(ok, "degenerate transforms keep the Direct2D canvas alive");
    DestroyWindow(hwnd);
}

// A window takes window settings only.
static_assert(std::is_constructible_v<App, AppOptions, Element (*)()>);
static_assert(!std::is_constructible_v<App, Modifier, Element (*)()>);
static_assert(!std::is_constructible_v<App, AppOptions>);

int main() {
    report(runApp(true) == 0, "closing the window exits with code 0");
    const int before = g_failed;
    const int code = runApp(false);   // reports if it never paints
    report(code == 0 && g_failed == before, "a second App runs in the same process");
    pointerTests();
    threadTests();
    keyTests();
    backendTests();
    themeTests();
    degenerateTransforms();
    return g_failed == 0 ? 0 : 1;
}
