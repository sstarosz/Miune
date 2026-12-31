// Miune — tests for App's Wayland window. It opens on a compositor inside of
// this program, which shows it to nobody (see test_compositor.hpp), so the
// tests can press keys, move the mouse and look at the pixels.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/app.hpp"
#include "miune/miune.hpp"
#include "test_compositor.hpp"

using namespace miune;
using miune_test::Compositor;

namespace {

int g_failed = 0;
void report(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failed;
}

template <typename Condition> bool waitFor(Condition condition) {
    for (int i = 0; i < 1000; ++i) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

constexpr Color kRed{200, 30, 30, 255};
constexpr Color kGreen{30, 180, 60, 255};

bool nearColor(Color actual, Color expected) {
    return std::abs(actual.r - expected.r) <= 4 && std::abs(actual.g - expected.g) <= 4 &&
           std::abs(actual.b - expected.b) <= 4;
}

// Runs a window while `drive` acts as its user on another thread, then closes
// it as its title bar would. Returns run()'s exit code.
int runApp(Compositor& compositor, App& app, const std::function<void()>& drive) {
    const int before = compositor.picture().count;
    std::thread driver([&] {
        if (waitFor([&] { return compositor.picture().count > before; })) {
            drive();
        } else {
            report(false, "the window paints its first frame");
        }
        if (compositor.hasWindow()) compositor.askToClose();
    });
    const int code = app.run();
    driver.join();
    return code;
}

// ---- the window ---------------------------------------------------------------

std::atomic<bool> g_keptIsGone{false};
struct Kept {
    Kept() = default;
    Kept(const Kept&) = delete;
    Kept& operator=(const Kept&) = delete;
    ~Kept() { g_keptIsGone = true; }
};

void windowTests(Compositor& compositor) {
    for (int run = 0; run < 2; ++run) { // twice in one process
        g_keptIsGone = false;
        App app({.title = "Wayland test ą", .width = 320, .height = 260}, []() -> Element {
            keep<Kept>();
            return Box(Modifier{}.fillMaxWidth().fillMaxHeight().background(kGreen));
        });
        report(app.nativeWindow() == nullptr, "there is no window before run()");
        const int code = runApp(compositor, app, [&] {
            const auto picture = compositor.picture();
            report(picture.width == 320 && picture.height == 260,
                   "the window has the size asked for");
            report(nearColor(picture.at(5, 5), kGreen) && nearColor(picture.at(315, 255), kGreen),
                   "it shows what the app draws");
            report(compositor.title() == "Wayland test ą", "the window has its title");
            report(app.nativeWindow() != nullptr, "nativeWindow() is the surface");
            compositor.resize(500, 400);
            report(waitFor([&] {
                       const auto larger = compositor.picture();
                       return larger.width == 500 && larger.height == 400 &&
                              nearColor(larger.at(495, 395), kGreen);
                   }),
                   "a resized window is drawn in its new size");
            // Nothing changes: nothing may be drawn.
            sleepMs(100);
            const int count = compositor.picture().count;
            sleepMs(300);
            report(compositor.picture().count == count, "an idle window draws nothing");
        });
        report(code == 0, "closing the window exits with code 0");
        report(g_keptIsGone, "what the screen keeps is destroyed before run() returns");
        report(!compositor.hasWindow(), "the window is gone when run() returns");
    }
}

void themeTests(Compositor& compositor) {
    App app({.width = 320, .height = 260, .theme = Theme::Dark()}, [] { return Text("Hello"); });
    runApp(compositor, app, [&] {
        const auto shows = [&](Color color) {
            const auto picture = compositor.picture();
            return nearColor(picture.at(5, 250), color) && nearColor(picture.at(315, 255), color);
        };
        report(shows(Theme::Dark().background), "a dark window is dark behind its content");
        app.post([&app] { app.composer().windowTheme() = Theme::Light(); });
        report(waitFor([&] { return shows(Theme::Light().background); }),
               "another theme redraws the window");
    });
}

void scaleTests(Compositor& compositor) {
    std::atomic<int> pressedAt{-1};
    // A green band from 100 to 200 DIPs: its edges are sharp only when it is drawn
    // in the screen's own pixels.
    App app({.width = 320, .height = 260}, [&pressedAt]() -> Element {
        return DrawArea(Modifier{}.fillMaxWidth().fillMaxHeight().background(kRed).pointerInput(
                            [&pressedAt](const PointerEvent& event) {
                                if (event.type == PointerEventType::Press)
                                    pressedAt = static_cast<int>(event.x);
                            }),
                        [](DrawScope& scope) { scope.fillRect(RectF{100, 0, 100, 260}, kGreen); });
    });
    runApp(compositor, app, [&] {
        compositor.setScale(1.5);
        report(waitFor([&] {
                   const auto picture = compositor.picture();
                   return picture.width == 480 && picture.height == 390;
               }),
               "at 150% the window has one and a half times the pixels");
        report(compositor.shownSize() == std::pair{320, 260}, "and keeps its size on the screen");
        const auto picture = compositor.picture();
        report(nearColor(picture.at(149, 200), kRed) && nearColor(picture.at(150, 200), kGreen) &&
                   nearColor(picture.at(299, 200), kGreen) && nearColor(picture.at(300, 200), kRed),
               "its edges are sharp");
        compositor.enter(150, 50);
        compositor.click();
        report(waitFor([&] { return pressedAt == 150; }), "the mouse stays in DIPs");
        compositor.resize(401, 301);
        report(waitFor([&] {
                   const auto resized = compositor.picture();
                   return resized.width == 602 && resized.height == 452;
               }) &&
                   compositor.shownSize() == std::pair{401, 301},
               "a resized window keeps the scale");
    });
}

// ---- mouse --------------------------------------------------------------------

std::atomic<int> g_presses{0}, g_releases{0}, g_cancels{0}, g_clicks{0}, g_dragged{-1};
std::atomic<int> g_maxItem{-1};

Element PointerScreen() {
    auto drag = watch(0);
    auto from = watch(0);
    return DrawArea(Modifier{}
                        .fillMaxWidth()
                        .fillMaxHeight()
                        .cursor(Cursor::Crosshair)
                        .pointerInput([drag, from](const PointerEvent& event) {
                            const int x = static_cast<int>(event.x);
                            if (event.type == PointerEventType::Press) {
                                from = x;
                                ++g_presses;
                            }
                            if (event.type == PointerEventType::Release) {
                                drag = x - from;
                                ++g_releases;
                            }
                            if (event.type == PointerEventType::Click) g_clicks = event.clicks;
                            if (event.type == PointerEventType::Cancel) ++g_cancels;
                        }),
                    [drag](DrawScope&) { g_dragged = drag; });
}

void mouseTests(Compositor& compositor) {
    App app({.width = 320, .height = 260}, PointerScreen);
    runApp(compositor, app, [&] {
        const int cursors = compositor.cursorChanges();
        compositor.enter(50.7, 50);
        report(waitFor([&] { return compositor.cursorChanges() > cursors; }),
               "the window sets the pointer's shape");
        compositor.button(BTN_RIGHT, true);
        compositor.moveTo(90, 50);
        compositor.button(BTN_RIGHT, false);
        report(waitFor([] { return g_releases == 1 && g_dragged == 40; }) && g_presses == 1,
               "a drag arrives in DIPs and repaints");
        compositor.click();
        compositor.click();
        report(waitFor([] { return g_clicks == 2; }), "a double click is counted");
        compositor.button(BTN_LEFT, true);
        compositor.leave();
        report(waitFor([] { return g_cancels == 1; }), "losing the pointer cancels the press");
    });

    App list({.width = 320, .height = 260}, []() -> Element {
        return LazyColumn(1000, 20, Modifier{}.fillMaxWidth().height(60), [](int item) -> Element {
            if (item > g_maxItem) g_maxItem = item;
            return Text(std::to_string(item));
        });
    });
    runApp(compositor, list, [&] {
        compositor.enter(50, 30);
        // Before the first scrolling, more items exist than the list shows.
        compositor.turnWheel(10);
        sleepMs(100);
        int first = g_maxItem;
        for (int i = 0; i < 40; ++i)
            compositor.turnWheel(0.25); // 480 DIPs in all
        report(waitFor([=] { return g_maxItem >= first + 24; }),
               "a wheel scrolls, also by less than a notch");
        sleepMs(100);
        first = g_maxItem;
        for (int i = 0; i < 20; ++i)
            compositor.swipe(10); // 200 DIPs
        report(waitFor([=] { return g_maxItem >= first + 10; }), "a touchpad scrolls");
        sleepMs(100);
        report(g_maxItem <= first + 11, "as far as the fingers move");
    });
}

// ---- keyboard -----------------------------------------------------------------

std::mutex g_keyMutex;
std::string g_toCopy;
std::string g_field;
std::vector<KeyEvent> g_events;
std::atomic<int> g_shortcuts{0};

std::string fieldText() {
    std::lock_guard lock(g_keyMutex);
    return g_field;
}
KeyEvent lastEvent() {
    std::lock_guard lock(g_keyMutex);
    return g_events.empty() ? KeyEvent{} : g_events.back();
}

void withCtrl(Compositor& compositor, std::uint32_t code) {
    compositor.press(KEY_LEFTCTRL);
    compositor.type(code);
    compositor.release(KEY_LEFTCTRL);
}

// With the keyboard in the field.
void copyAndPaste(Compositor& compositor) {
    withCtrl(compositor, KEY_A);
    compositor.copyElsewhere("Gdańsk\r\n", {"image/png", "text/plain", "UTF8_STRING"});
    withCtrl(compositor, KEY_V);
    report(waitFor([] { return fieldText() == "Gdańsk"; }) &&
               compositor.askedFor() == "UTF8_STRING",
           "Ctrl+V pastes what another program copied");
    compositor.copyElsewhere("a picture", {"image/png"});
    withCtrl(compositor, KEY_V);
    compositor.type(KEY_Z);
    report(waitFor([] { return fieldText() == "Gdańskz"; }), "a picture pastes nothing");

    withCtrl(compositor, KEY_A);
    withCtrl(compositor, KEY_X);
    report(waitFor([] { return fieldText().empty(); }) &&
               waitFor([&] { return compositor.copiedByWindow() == "Gdańskz"; }),
           "Ctrl+X gives the text to other programs");
    withCtrl(compositor, KEY_V);
    withCtrl(compositor, KEY_V);
    report(waitFor([] { return fieldText() == "GdańskzGdańskz"; }),
           "the window pastes what it copied itself");

    // More than fits into a pipe, so the two have to take turns.
    const std::string book(300'000, 'b');
    compositor.copyElsewhere("", {"text/plain"});
    g_toCopy = book;
    compositor.type(KEY_F5);
    report(waitFor([&] { return compositor.copiedByWindow(1000).size() >= 1000; }),
           "a program may stop reading");
    report(compositor.copiedByWindow() == book, "a long text arrives whole");
}

void keyTests(Compositor& compositor) {
    const State<std::string> text = State(std::string());
    App app({.width = 320, .height = 260}, elementRoot([text]() -> Element {
                {
                    std::lock_guard lock(g_keyMutex);
                    g_field = text.value();
                }
                return Column(Modifier{}
                                  .fillMaxWidth()
                                  .fillMaxHeight()
                                  .onKey([](const KeyEvent& event) {
                                      std::lock_guard lock(g_keyMutex);
                                      g_events.push_back(event);
                                      return false;
                                  })
                                  .shortcut(Key::F5, [] { copyToClipboard(g_toCopy); })
                                  .shortcut(Char{'k'}, [] { ++g_shortcuts; }),
                              TextField(text, Modifier{}.width(200)));
            }));
    runApp(compositor, app, [&] {
        compositor.type(KEY_K);
        report(waitFor([] { return g_shortcuts == 1; }), "a letter reaches its shortcut");

        compositor.press(KEY_LEFTCTRL);
        compositor.press(KEY_LEFTSHIFT);
        compositor.type(KEY_S);
        report(waitFor([] { return lastEvent().key == Key::S; }) &&
                   lastEvent().mods == (Mods::Ctrl | Mods::Shift) && lastEvent().ch == U'S',
               "a key comes with its modifiers and its character");
        compositor.release(KEY_LEFTSHIFT);
        compositor.release(KEY_LEFTCTRL);

        compositor.type(KEY_TAB); // into the field
        compositor.type(KEY_K);
        compositor.press(KEY_LEFTSHIFT);
        compositor.type(KEY_A);
        compositor.type(KEY_1);
        compositor.release(KEY_LEFTSHIFT);
        report(waitFor([] { return fieldText() == "kA!"; }) && g_shortcuts == 1,
               "a focused field takes the letters");
        compositor.press(KEY_RIGHTALT); // AltGr
        compositor.type(KEY_A);
        compositor.type(KEY_L);
        compositor.release(KEY_RIGHTALT);
        report(waitFor([] { return fieldText() == "kA!ął"; }), "AltGr types Polish letters");
        compositor.press(KEY_LEFTCTRL);
        compositor.type(KEY_B);
        compositor.release(KEY_LEFTCTRL);
        compositor.type(KEY_BACKSPACE);
        report(waitFor([] { return fieldText() == "kA!ą"; }),
               "Backspace deletes, and Ctrl with a letter types nothing");

        compositor.press(KEY_X);
        report(waitFor([] { return fieldText().ends_with("xxxxx"); }), "a held key repeats");
        compositor.release(KEY_X);
        sleepMs(60);
        const std::string held = fieldText();
        sleepMs(200);
        report(fieldText() == held, "until it is released");
        copyAndPaste(compositor);
        compositor.type(KEY_ESC);
        sleepMs(100);
        report(compositor.hasWindow(), "Escape in a focused field keeps the window");
        compositor.type(KEY_ESC);
        report(waitFor([&] { return !compositor.hasWindow(); }),
               "Escape with nothing focused closes the window");
    });
}

// ---- threads, coroutines and frames ----------------------------------------------

std::atomic<int> g_painted{0}, g_ticks{0}, g_frames{0};
std::atomic<long long> g_value{-1};

void loopTests(Compositor& compositor) {
    const CrossThreadState<long long> value(0);
    App app({.width = 320, .height = 260}, elementRoot([value]() -> Element {
                startSectionCoroutine([]() -> SectionCoroutine {
                    while (true) {
                        co_await delay(20);
                        ++g_ticks;
                    }
                });
                return DrawArea(Modifier{}.fillMaxWidth().fillMaxHeight().background(kRed),
                                [value](DrawScope&) {
                                    g_value = value.copy();
                                    ++g_painted;
                                });
            }));
    std::atomic<bool> early{false}, late{false};
    const auto uiThread = std::this_thread::get_id();
    app.post([&] { early = std::this_thread::get_id() == uiThread; });
    runApp(compositor, app, [&] {
        report(early, "a function posted before run() runs on the UI thread");
        app.post([&] { late = std::this_thread::get_id() == uiThread; });
        report(waitFor([&] { return late.load(); }),
               "a function posted from another thread runs on the UI thread");
        report(waitFor([] { return g_ticks >= 5; }), "delay() runs without a fixed timer");

        std::atomic<bool> stop{false};
        std::thread flood([&] {
            while (!stop)
                value.update([](long long& number) { ++number; });
        });
        const int painted = g_painted;
        const int ticks = g_ticks;
        report(waitFor([=] { return g_painted >= painted + 20 && g_ticks >= ticks + 10; }),
               "a busy thread leaves room to paint and for coroutines");
        stop = true;
        flood.join();

        compositor.hide(true);
        value = -2;
        sleepMs(100); // at most the one frame that was already allowed
        const int hidden = g_painted;
        const int before = g_ticks;
        value = -3;
        report(waitFor([=] { return g_ticks >= before + 5; }) && g_painted == hidden,
               "a hidden window does not draw, and its coroutines go on");
        compositor.hide(false);
        report(waitFor([] { return g_value == -3; }), "it draws again when it is seen");
    });
    app.post([] {}); // the window is gone; nothing happens
    value = 1;

    App animated({.width = 320, .height = 260}, []() -> Element {
        startSectionCoroutine([]() -> SectionCoroutine {
            while (true) {
                co_await withFrameMillis();
                ++g_frames;
            }
        });
        return Text("coroutines running");
    });
    runApp(compositor, animated, [&] {
        report(waitFor([] { return g_frames >= 5; }), "withFrameMillis() runs");
        const int before = g_frames;
        sleepMs(500);
        const int frames = g_frames - before;
        report(frames > 10 && frames < 100, "at about the rate of a display");
    });
}

void noDisplayTests() {
    setenv("WAYLAND_DISPLAY", "there-is-none", 1);
    int reports = 0;
    App app({.title = "none", .onError = [&reports](const std::string&) { ++reports; }},
            []() -> Element { return Text("none"); });
    report(app.run() == 1 && reports == 1, "without a display, run() says so and returns 1");
}

} // namespace

// A window takes window settings only.
static_assert(std::is_constructible_v<App, AppOptions, Element (*)()>);
static_assert(!std::is_constructible_v<App, Modifier, Element (*)()>);
static_assert(!std::is_constructible_v<App, AppOptions>);

int main() {
    // The compositor knows shared memory only, so the driver has to be the one
    // that draws on the CPU; and no plugin that draws a title bar.
    setenv("VK_LOADER_DRIVERS_SELECT", "*lvp*", 1);
    setenv("LIBDECOR_PLUGIN_DIR", "/nonexistent", 1);
    {
        Compositor compositor("pl");
        windowTests(compositor);
        themeTests(compositor);
        scaleTests(compositor);
        mouseTests(compositor);
        keyTests(compositor);
        loopTests(compositor);
    }
    noDisplayTests();
    std::printf("wayland app tests: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
