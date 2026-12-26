// Miune ??? tests for tooltips (Modifier::tooltip).

#include <cstdio>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::Scene;

namespace {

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

// "speed" at (0, 0) and "rate" under it, each 40 high; "plain" without one.
Element Screen() {
    return Column(Box(Modifier{}.height(40).tooltip("How fast it goes"), Text("speed")),
                  Box(Modifier{}.height(40).tooltip("How fast it turns"), Text("rate")),
                  Text("plain"));
}

void test_shows_after_a_rest() {
    Scene s(elementRoot(Screen), 400, 300);
    s.composer.handleMouseMove(10, 10);
    s.frame();
    CHECK(s.composer.nextEffectDeadlineMs() == 500); // the wait started at 0
    s.advance(499);
    CHECK(!s.canvas.findText("How fast it goes"));
    CHECK(s.advance(1));
    CHECK(s.canvas.findText("How fast it goes"));
    CHECK(s.composer.tooltipNode() != nullptr);
    CHECK(s.composer.nextEffectDeadlineMs() == -1); // nothing to wait for
    // Below the pointer, on top of everything.
    const Rect r = s.composer.tooltipRect();
    CHECK(r.x == 10 && r.y == 30);
    CHECK(s.canvas.calls.back().kind == test::DrawCall::Kind::PopClip);
    std::printf("ok: a tooltip shows after the pointer rests\n");
}

void test_moving_on() {
    Scene s(elementRoot(Screen), 400, 300);
    s.composer.handleMouseMove(10, 10);
    s.advance(0);   // the wait starts at the first frame after the move
    s.advance(600);
    CHECK(s.canvas.findText("How fast it goes"));
    s.composer.handleMouseMove(12, 50); // onto "rate": the wait starts again
    CHECK(s.frame());
    CHECK(!s.canvas.findText("How fast it goes"));
    s.advance(400);
    CHECK(!s.canvas.findText("How fast it turns"));
    s.advance(100);
    CHECK(s.canvas.findText("How fast it turns"));
    s.composer.handleMouseMove(12, 90); // onto "plain": none
    s.advance(1000);
    CHECK(!s.canvas.findText("How fast it turns"));
    CHECK(s.composer.tooltipNode() == nullptr);
    s.composer.handleMouseMove(12, 10);
    s.composer.handleMouseLeave(); // out of the window
    s.advance(1000);
    CHECK(!s.canvas.findText("How fast it goes"));
    std::printf("ok: a tooltip follows the element under the pointer\n");
}

void test_press_hides() {
    Scene s(elementRoot(Screen), 400, 300);
    s.composer.handleMouseMove(10, 10);
    s.advance(0);
    s.advance(600);
    CHECK(s.canvas.findText("How fast it goes"));
    s.composer.handleMouseDown(10, 10);
    s.composer.handleMouseUp(10, 10);
    s.frame();
    CHECK(!s.canvas.findText("How fast it goes"));
    s.advance(1000); // not again while the pointer stays
    CHECK(!s.canvas.findText("How fast it goes"));
    CHECK(s.composer.nextEffectDeadlineMs() == -1);
    s.composer.handleMouseMove(10, 50);
    s.advance(0);
    s.advance(500);
    CHECK(s.canvas.findText("How fast it turns"));
    s.composer.handleKeyDown(Key::Space);
    s.frame();
    CHECK(!s.canvas.findText("How fast it turns"));
    std::printf("ok: a press or a key hides a tooltip\n");
}

void test_wraps_and_stays_inside() {
    const std::string longText =
        "A long explanation of what this value means, written in plain words, that "
        "does not fit on one line of a tooltip";
    Scene s(elementRoot([&]() -> Element {
                return Box(Modifier{}.size(400, 300).tooltip(longText), Text("x"));
            }),
            400,
            300);
    s.composer.handleMouseMove(380, 290); // the bottom right corner
    s.advance(0);
    s.advance(500);
    const auto texts = s.canvas.texts();
    CHECK(texts.size() == 1 + 3); // "x" and three lines of at most 43 characters
    const Rect r = s.composer.tooltipRect();
    CHECK(r.w <= Composer::kTooltipMaxWidth);
    CHECK(r.right() <= 400 && r.bottom() <= 300);
    CHECK(r.bottom() <= 290); // above the pointer
    std::printf("ok: a long tooltip wraps and stays in the window\n");
}

void test_element_goes_away() {
    State<bool> shown = mutableStateOf(true);
    Scene s(elementRoot([shown]() -> Element {
                return Column(If(shown.value(),
                                 [] { return Box(Modifier{}.height(40).tooltip("tip"), Text("a")); }),
                              Text("b"));
            }),
            400,
            300);
    s.composer.handleMouseMove(5, 5);
    s.advance(0);
    s.advance(500);
    CHECK(s.canvas.findText("tip"));
    shown = false;
    s.frame();
    CHECK(!s.canvas.findText("tip"));
    CHECK(s.composer.tooltipNode() == nullptr);
    CHECK(s.errors.empty());
    std::printf("ok: a tooltip goes with its element\n");
}

} // namespace

int main() {
    test_shows_after_a_rest();
    test_moving_on();
    test_press_hides();
    test_wraps_and_stays_inside();
    test_element_goes_away();
    std::printf("Tooltip tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
