// Miune — headless tests for Modifier::pointerInput.
//
// An element gets presses, releases, drags, moves and wheel turns with local
// coordinates. A press captures the pointer; a declined press or wheel goes to
// what is beneath; nothing is delivered outside of a scroll viewport.

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"

using namespace miune;

namespace {

// ---------------------------------------------------------------------------
// Minimal test framework (same shape as dsl_tests.cpp)
// ---------------------------------------------------------------------------
struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

constexpr PointerButton L = PointerButton::Left;
constexpr PointerButton R = PointerButton::Right;
constexpr PointerButton M = PointerButton::Middle;

// "press L 10,20", "drag L 15,20 (5,0)", "wheel 1.5 10,20" ...
std::string str(const PointerEvent& e) {
    static const char* names[] = {"press", "release", "click", "drag",
                                  "move",  "leave",   "wheel", "cancel"};
    auto num = [](float v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", static_cast<double>(v));
        return std::string(buf);
    };
    std::string s = names[static_cast<int>(e.type)];
    if (e.button == L) s += " L";
    if (e.button == R) s += " R";
    if (e.button == M) s += " M";
    if (e.type == PointerEventType::Wheel)
        s += std::string(e.horizontal ? " h" : " ") + num(e.wheel);
    if (e.type == PointerEventType::Click) s += " x" + std::to_string(e.clicks);
    s += " " + num(e.x) + "," + num(e.y);
    if (e.type == PointerEventType::Drag) s += " (" + num(e.dx) + "," + num(e.dy) + ")";
    return s;
}

using Log = std::vector<std::string>;

// A handler that records every event.
auto record(Log& log) {
    return [&log](const PointerEvent& e) { log.push_back(str(e)); };
}
// Records as well, but declines presses and wheel turns.
auto decline(Log& log) {
    return [&log](const PointerEvent& e) {
        log.push_back(str(e));
        return false;
    };
}

// The events since the last call.
Log take(Log& log) {
    Log out = std::move(log);
    log.clear();
    return out;
}

struct Scene {
    Composer comp;
    explicit Scene(Composer::RootFn root) : comp(std::move(root)) {
        comp.setViewport(400, 300);
        comp.update();
    }
    void click(int x, int y) {
        comp.handleMouseDown(x, y);
        comp.handleMouseUp(x, y);
    }
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_press_drag_release() {
    Log log;
    Size size;
    Mods mods = Mods::Shift | Mods::Ctrl | Mods::Alt;
    Scene s(elementRoot([&]() -> Element {
        return Column(
            Modifier{}.padding(10, 20),
            DrawArea(Modifier{}.size(100, 50).padding(5).pointerInput(
                         [&](const PointerEvent& e) {
                             log.push_back(str(e));
                             size = e.size;
                             mods = e.mods;
                         }),
                     [](DrawScope&) {}));
    }));
    // The area starts at (15, 25): column padding + its own.
    s.comp.handleMouseDown(25, 45, L, Mods::Ctrl);
    CHECK((take(log) == Log{"press L 10,20"}));
    CHECK(size.w == 90 && size.h == 40);
    CHECK(mods == Mods::Ctrl);
    s.comp.handleMouseMove(30, 44, Mods::Shift);
    CHECK(mods == Mods::Shift);
    s.comp.handleMouseMove(30, 44);    // no movement: no event
    s.comp.handleMouseMove(300, 5);    // past the edges: still captured
    s.comp.handleMouseLeave();         // ... even out of the window
    s.comp.handleMouseMove(-10, 5);
    CHECK((take(log) == Log{"drag L 15,19 (5,-1)", "drag L 285,-20 (270,-39)",
                            "drag L -25,-20 (-310,0)"}));
    s.comp.handleMouseUp(-10, 5);
    CHECK((take(log) == Log{"release L -25,-20", "leave -25,-20"}));
    s.comp.handleMouseMove(300, 200);
    CHECK(log.empty());                // released: outside moves are not ours
    std::printf("ok: press, captured drag and release in local coordinates\n");
}

static void test_hover() {
    Log a, b;
    Scene s(elementRoot([&]() -> Element {
        return Row(Box(Modifier{}.size(50, 50).pointerInput(record(a))),
                   Box(Modifier{}.size(50, 50).pointerInput(record(b))));
    }));
    s.comp.handleMouseMove(10, 10);
    s.comp.handleMouseMove(60, 10);
    CHECK((take(a) == Log{"move 10,10", "leave 60,10"}));
    CHECK((take(b) == Log{"move 10,10"}));
    s.comp.handleMouseLeave();   // the window
    CHECK((take(b) == Log{"leave 10,10"}));
    CHECK(a.empty());
    std::printf("ok: move and leave follow the hovered element\n");
}

static void test_buttons() {
    Log log;
    Scene s(elementRoot([&]() -> Element {
        return Box(Modifier{}.size(100, 100).pointerInput(record(log)));
    }));
    s.comp.handleMouseDown(1, 1, R);
    s.comp.handleMouseDown(1, 1, L);     // a second button: no click any more
    s.comp.handleMouseMove(2, 1);
    s.comp.handleMouseUp(2, 1, R);       // the drag goes on with the other
    s.comp.handleMouseMove(3, 1);
    s.comp.handleMouseUp(3, 1, M);       // never pressed here: ignored
    s.comp.handleMouseUp(3, 1, L);
    s.comp.handleMouseMove(4, 1);
    CHECK((take(log) == Log{"press R 1,1", "press L 1,1", "drag R 2,1 (1,0)",
                            "release R 2,1", "drag L 3,1 (1,0)", "release L 3,1",
                            "move 4,1"}));
    std::printf("ok: all buttons, one capture\n");
}

// A press is a click until it moved kDragSlop (4) DIPs, then it is a drag.
static void test_click_or_drag() {
    Log log;
    Scene s(elementRoot([&]() -> Element {
        return Box(Modifier{}.size(100, 100).pointerInput(record(log)));
    }));
    s.comp.handleMouseDown(10, 10, R);
    s.comp.handleMouseMove(13, 7);             // an unsteady hand
    s.comp.handleMouseUp(13, 7, R);
    CHECK((take(log) == Log{"press R 10,10", "release R 13,7", "click R x1 13,7"}));
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseMove(12, 10);
    s.comp.handleMouseMove(14, 10);            // the whole distance so far
    s.comp.handleMouseMove(11, 10);            // coming back is still a drag
    s.comp.handleMouseMove(10, 10);
    s.comp.handleMouseUp(10, 10);
    CHECK((take(log) == Log{"press L 10,10", "drag L 14,10 (4,0)", "drag L 11,10 (-3,0)",
                            "drag L 10,10 (-1,0)", "release L 10,10"}));
    std::printf("ok: a press is either a click or a drag\n");
}

static void test_double_click() {
    std::vector<int> clicks;
    Scene s(elementRoot([&]() -> Element {
        auto h = [&](const PointerEvent& e) {
            if (e.type == PointerEventType::Click) clicks.push_back(e.clicks);
        };
        return Row(Box(Modifier{}.size(50, 50).pointerInput(h)),
                   Box(Modifier{}.size(50, 50).pointerInput(h)));
    }));
    auto click = [&](int x, long long t, PointerButton b = L) {
        s.comp.handleMouseDown(x, 10, b, Mods::None, t);
        s.comp.handleMouseUp(x, 10, b);
    };
    auto counts = [&](std::vector<int> want) {
        const bool ok = clicks == want;
        clicks.clear();
        return ok;
    };
    click(10, 1000); click(11, 1400); click(10, 1900);
    CHECK(counts({1, 2, 3}));
    click(10, 3000); click(10, 3501);                  // too slow
    CHECK(counts({1, 1}));
    click(10, 5000); click(30, 5100);                  // elsewhere
    CHECK(counts({1, 1}));
    click(10, 6000); click(10, 6100, R);               // another button
    CHECK(counts({1, 1}));
    click(49, 7000); click(50, 7100);                  // another element
    CHECK(counts({1, 1}));
    click(10, -1); click(10, -1);                      // the host has no clock
    CHECK(counts({1, 1}));
    click(10, 8000);
    s.comp.handleMouseDown(10, 10, L, Mods::None, 8100);        // a drag in between
    s.comp.handleMouseMove(20, 10);
    s.comp.handleMouseMove(10, 10);
    s.comp.handleMouseUp(10, 10);
    click(10, 8200);
    CHECK(counts({1, 1}));
    s.comp.setDoubleClickTime(900);
    click(10, 9500); click(10, 10300);
    CHECK(counts({1, 2}));
    std::printf("ok: double clicks are counted\n");
}

// Widgets on top keep their clicks, and use the left button only.
static void test_widgets_on_top() {
    Log log;
    int clicks = 0;
    Scene s(elementRoot([&]() -> Element {
        return Box(Modifier{}.size(200, 100).pointerInput(record(log)),
                   Button("ok", Modifier{}.size(50, 30).clickable([&] { ++clicks; })));
    }));
    s.click(10, 10);
    CHECK(clicks == 1);
    CHECK(log.empty());
    s.comp.handleMouseDown(10, 10, R);
    s.comp.handleMouseUp(10, 10, R);
    CHECK(clicks == 1);
    CHECK(log.empty());   // not through the button
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseMove(100, 50);          // the button holds the press
    s.comp.handleMouseDown(100, 50, R);
    s.comp.handleMouseUp(100, 50, R);
    CHECK(log.empty());
    s.comp.handleMouseUp(100, 50);
    s.comp.handleMouseMove(101, 50);
    CHECK((take(log) == Log{"move 101,50"}));
    CHECK(clicks == 1);
    std::printf("ok: widgets above keep their input\n");
}

static void test_declined_press() {
    Log top, bottom;
    int clicks = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(
            Box(Modifier{}.size(100, 50).pointerInput(record(bottom)),
                Box(Modifier{}.size(100, 50).pointerInput(decline(top)))),
            Box(Modifier{}.size(100, 50).clickable([&] { ++clicks; })
                          .pointerInput(decline(top))),
            Box(Modifier{}.size(100, 50).clickable([&] { ++clicks; })
                          .pointerInput(record(top))));
    }));
    s.click(10, 10);   // overlay -> the element beneath gets the whole press
    CHECK((take(top) == Log{"press L 10,10"}));
    CHECK((take(bottom) == Log{"press L 10,10", "release L 10,10",
                               "click L x1 10,10", "leave 10,10"}));
    CHECK(clicks == 0);
    s.click(10, 60);   // -> the element's own clickable
    CHECK(clicks == 1);
    s.click(10, 110);  // taken: no click as well
    CHECK(clicks == 1);
    std::printf("ok: a declined press goes to what is beneath\n");
}

static void test_press_drops_focus() {
    Log log;
    Scene s(elementRoot([&]() -> Element {
        return Column(Button("b", Modifier{}.size(50, 30).clickable([] {})),
                      Box(Modifier{}.size(50, 30).pointerInput(record(log))));
    }));
    s.click(10, 10);
    CHECK(s.comp.focusedNode() != nullptr);
    s.click(10, 40);
    CHECK(s.comp.focusedNode() == nullptr);
    std::printf("ok: a press on a pointerInput element drops focus\n");
}

static void test_wheel() {
    Log taken, declined;
    Scene s(elementRoot([&]() -> Element {
        return ScrollColumn(
            Modifier{}.size(100, 100),
            Box(Modifier{}.size(100, 50).pointerInput(record(taken)),
                Button("on top", Modifier{}.size(40, 20))),
            Box(Modifier{}.size(100, 50).pointerInput(decline(declined))),
            Spacer(Modifier{}.size(100, 400)));
    }));
    auto* sc = static_cast<ScrollColumnNode*>(s.comp.rootNode());
    s.comp.handleMouseWheel(10, 10, 0.5f, false, Mods::Ctrl);   // over the button
    s.comp.handleMouseWheel(60, 10, -2.f, true);
    CHECK((take(taken) == Log{"wheel 0.5 10,10", "wheel h-2 60,10"}));
    CHECK(sc->scrollY == 0);
    s.comp.handleMouseWheel(10, 60, -1.f);   // declined: the container scrolls
    CHECK((take(declined) == Log{"wheel -1 10,10"}));
    CHECK(sc->scrollY == 48);
    s.comp.update();
    // While dragging, the wheel stays with the element, wherever the pointer is.
    s.comp.handleMouseDown(10, 10, M);       // now the declining one is at 2..52
    CHECK((take(declined) == Log{"press M 10,8"}));
    s.comp.handleMouseUp(10, 10, M);
    s.comp.handleMouseDown(10, 1);           // the last row of the other one
    s.comp.handleMouseWheel(10, 70, 1.f);
    CHECK((take(taken) == Log{"press L 10,49", "wheel 1 10,118"}));
    CHECK(sc->scrollY == 48);
    std::printf("ok: the wheel goes to the element or scrolls\n");
}

// Regression: content scrolled out of its viewport took the clicks of what is
// drawn above and below the viewport.
static void test_clipped_by_viewport() {
    Log log;
    int above = 0, item = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(
            Button("above", Modifier{}.size(100, 40).clickable([&] { ++above; })),
            ScrollColumn(Modifier{}.size(100, 60).padding(0, 5),
                         Box(Modifier{}.size(100, 100).clickable([&] { ++item; })),
                         Box(Modifier{}.size(100, 100).pointerInput(record(log)))));
    }));
    s.comp.handleMouseWheel(10, 60, -1.f);
    s.comp.update();
    s.click(10, 20);
    CHECK(above == 1 && item == 0);
    s.click(10, 60);
    CHECK(item == 1);
    s.click(10, 42);                          // in the viewport's padding
    s.click(10, 150);                         // below the viewport
    s.comp.handleMouseMove(10, 150);
    s.comp.handleMouseWheel(10, 150, 1.f);
    CHECK(above == 1 && item == 1);
    CHECK(log.empty());
    std::printf("ok: no input outside of a scroll viewport\n");
}

static void test_cancel() {
    Log log;
    int clicks = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(Box(Modifier{}.size(50, 50).pointerInput(record(log))),
                      Button("b", Modifier{}.size(50, 50).clickable([&] { ++clicks; })));
    }));
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseCancel();
    CHECK((take(log) == Log{"press L 10,10", "cancel 10,10", "leave 10,10"}));
    s.comp.handleMouseUp(10, 10);             // a late release means nothing
    s.comp.handleMouseMove(11, 10);
    CHECK((take(log) == Log{"move 11,10"}));
    s.comp.handleMouseDown(10, 60);
    s.comp.handleMouseCancel();
    s.comp.handleMouseUp(10, 60);
    CHECK(clicks == 0);
    s.comp.handleMouseCancel();               // nothing held: no-op
    std::printf("ok: losing the mouse cancels a press\n");
}

// The element keeps the pointer while its section recomposes, and the events
// go to the newest handler.
static void test_recomposition_while_dragging() {
    State<float> x = mutableStateOf(0.f);
    int builds = 0;
    Scene s(elementRoot([&, x]() -> Element {
        const float captured = x;   // the handler continues from this value
        ++builds;
        return Box(Modifier{}.size(100, 100).pointerInput(
            [x, captured](const PointerEvent& e) mutable {
                if (e.type == PointerEventType::Drag) x = captured + e.dx;
            }));
    }));
    s.comp.handleMouseDown(10, 10);
    for (int i = 1; i <= 3; ++i) {
        s.comp.handleMouseMove(10 + i * 5, 10);
        CHECK(s.comp.needsRepaint());
        CHECK(s.comp.update());
    }
    CHECK(x.value() == 15.f);
    CHECK(builds == 4);
    std::printf("ok: dragging survives recomposition\n");
}

static void test_removed_while_dragging() {
    State<bool> show = mutableStateOf(true);
    Log log;
    Scene s(elementRoot([&, show]() -> Element {
        return Column(
            Modifier{}.size(100, 100),
            If(show, [&log] { return Box(Modifier{}.size(100, 50).pointerInput(record(log))); }),
            Text("x"));
    }));
    s.comp.handleMouseMove(5, 5);
    s.comp.handleMouseDown(10, 10);
    take(log);
    show = false;
    s.comp.update();
    s.comp.handleMouseMove(20, 20);
    s.comp.handleMouseWheel(20, 20, 1.f);
    s.comp.handleMouseUp(20, 20);
    s.comp.handleMouseLeave();
    CHECK(log.empty());
    std::printf("ok: removing the element ends the drag\n");
}

static void test_throwing_handler() {
    Scene s(elementRoot([]() -> Element {
        return Box(Modifier{}.size(100, 100).pointerInput([](const PointerEvent&) {
            throw std::runtime_error("boom");
        }));
    }));
    std::vector<std::string> errors;
    s.comp.setErrorHandler([&](const std::string& e) { errors.push_back(e); });
    s.click(10, 10);
    CHECK(errors.size() == 3 && errors[0] == "pointer handler threw: boom");
    std::printf("ok: a throwing pointer handler is reported\n");
}

} // namespace

int main() {
    test_press_drag_release();
    test_hover();
    test_buttons();
    test_click_or_drag();
    test_double_click();
    test_widgets_on_top();
    test_declined_press();
    test_press_drops_focus();
    test_wheel();
    test_clipped_by_viewport();
    test_cancel();
    test_recomposition_while_dragging();
    test_removed_while_dragging();
    test_throwing_handler();
    std::printf("Pointer tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
