// Miune — tests for the headless testing helper (miune/testing).

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/choice.hpp"
#include "miune/core/draw_scope.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::DrawCall;
using test::RecordingCanvas;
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

using Texts = std::vector<std::string>;

// The example of the README.
Element Counter() {
    auto count = watch(0);
    return Column(Text(std::to_string(count)),
                  Button("+1", Modifier{}.key("add").clickable([count] { count = count + 1; })));
}

void test_scene() {
    Scene s(elementRoot(Counter), 400, 300);
    CHECK((s.canvas.texts() == Texts{"0", "+1"}));
    CHECK(!s.frame());                             // nothing to do
    CHECK((s.canvas.texts() == Texts{"0", "+1"}));   // still the last picture
    CHECK(s.clickText("+1"));
    CHECK(s.frame());
    CHECK((s.canvas.texts() == Texts{"1", "+1"}));
    CHECK(!s.clickText("no such text"));
    const Node* add = s.node("add");
    CHECK(add && add->kind == NodeKind::Button && add->bounds.h > 0);
    if (add) s.click(*add);
    s.frame();
    CHECK(s.canvas.findText("2"));
    CHECK(s.node("nothing") == nullptr);
    CHECK(s.canvas.clipsBalanced() && s.errors.empty());
    std::printf("ok: a scene composes, draws and takes clicks\n");
}

void test_nodes() {
    Scene s(elementRoot([]() -> Element {
        return Column(Text("a"), Row(Button("b"), Button("c")));
    }));
    const auto all = s.nodes();
    CHECK(all.size() == 5);
    CHECK(!all.empty() && all[0] == s.composer.rootNode());
    const auto buttons = s.nodes(NodeKind::Button);
    CHECK(buttons.size() == 2);
    CHECK(buttons.size() == 2 && buttons[0]->bounds.right() <= buttons[1]->bounds.x);
    std::printf("ok: nodes and their bounds\n");
}

void test_popup_text_is_on_top() {
    State<int> sel = State(0);
    Scene s(elementRoot([sel]() -> Element { return Dropdown(sel, {"a", "b"}); }));
    s.clickText("a");
    s.frame();
    CHECK((s.canvas.texts() == Texts{"a", "a", "b"}));
    const DrawCall* a = s.canvas.findText("a");
    CHECK(a && a->rect.y > 20.f);   // the one in the list, below the box
    s.clickText("b");
    CHECK(sel.value() == 1);
    std::printf("ok: the topmost text is found\n");
}

void test_recorded_calls() {
    Scene s(elementRoot([]() -> Element {
        return DrawArea(Modifier{}.size(100, 100).padding(0), [](DrawScope& d) {
            d.pushTransform(Affine2D::translate(10.f, 20.f));
            d.fillRect(RectF{0.5f, 1, 2, 3}, Color{1, 2, 3});
            d.drawPolyline({{0, 0}, {5, 5}}, Color{4, 5, 6}, 2.f);
            d.fillPolygon({{0, 0}, {4, 0}, {0, 4}}, Color{});
            d.popTransform();
        });
    }));
    const auto rects = s.canvas.of(DrawCall::Kind::FillRect);
    CHECK(rects.size() == 1);
    if (rects.size() == 1) {
        CHECK(rects[0].rect.x == 0.5f && rects[0].rect.h == 3.f);
        CHECK((rects[0].color == Color{1, 2, 3}));
        CHECK(rects[0].transform.apply({0, 0}).x == 10.f);
    }
    const auto lines = s.canvas.of(DrawCall::Kind::Line);
    CHECK(lines.size() == 1 && lines[0].points.size() == 2 && lines[0].stroke.width == 2.f);
    CHECK(s.canvas.of(DrawCall::Kind::Polygon).size() == 1);
    CHECK(!s.canvas.of(DrawCall::Kind::PushClip).empty());
    CHECK(s.canvas.clipsBalanced());
    std::printf("ok: drawing calls are recorded\n");
}

void test_canvas() {
    RecordingCanvas cv;
    CHECK(cv.measureText("ab\xC3\xA9", Font{}).w == 3 * 7);   // code points
    cv.charWidth = 10;
    cv.lineHeight = 20;
    CHECK(cv.measureText("ab", Font{}).w == 20 && cv.measureText("", Font{}).h == 20);
    cv.popClip();
    CHECK(!cv.clipsBalanced());
    cv.clear();
    CHECK(cv.clipsBalanced() && cv.calls.empty());
    std::printf("ok: the canvas alone\n");
}

void test_time() {
    State<int> ticks = State(0);
    Scene s(elementRoot([ticks]() -> Element {
        startSectionCoroutine([ticks]() -> SectionCoroutine {
            co_await delay(100);
            ticks = ticks + 1;
        });
        return Text(std::to_string(ticks));
    }));
    s.advance(0);   // the coroutine starts
    s.advance(99);
    CHECK(ticks.value() == 0);
    CHECK(s.advance(1));
    CHECK(ticks.value() == 1 && s.canvas.findText("1"));
    std::printf("ok: time moves on for coroutines\n");
}

void test_errors() {
    Scene s(elementRoot([]() -> Element {
        return Button("x", Modifier{}.clickable([] { throw 1; }));
    }));
    s.clickText("x");
    CHECK(s.errors.size() == 1);
    std::printf("ok: errors are collected\n");
}

// A value that is no State: the drawing changes, and nothing asks for it to be
// drawn again. A window would show the old picture.
void test_old_picture() {
    float length = 10.f;
    const State<int> clicks(0);
    Scene s(elementRoot([&length, clicks] {
                return Column(Section([clicks] {
                                  return Button("go " + std::to_string(clicks), Modifier{}.clickable(
                                                                                   [clicks] {
                                                                                       ++clicks;
                                                                                   }));
                              }),
                              DrawArea(Modifier{}.size(50, 50), [&length](DrawScope& d) {
                                  d.fillRect({0, 0, length, 5}, Colors::primary);
                              }));
            }),
            200, 200);
    s.clickText("go 0");
    s.frame();
    CHECK(s.errors.empty());
    length = 20.f;
    s.clickText("go 1");
    s.frame();
    CHECK(s.errors.size() == 1 && s.errors[0].contains("old picture"));
    std::printf("ok: a change that nothing draws again is an error\n");
}

void test_out_of_reach() {
    const auto box = [](const char* key) { return Box(Modifier{}.key(key).size(250, 250)); };
    const auto tall = [box] { return Column(box("first"), box("second")); };
    const auto wide = [box] { return Row(box("first"), box("second")); };
    Scene fits(elementRoot(tall), 250, 500);
    CHECK(fits.outOfReach().empty());
    Scene cut(elementRoot(tall), 250, 499);
    CHECK(cut.outOfReach().size() == 1 && cut.outOfReach()[0]->key == "second");
    const auto scrolls = [](auto content) {
        return elementRoot([content] {
            return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight(), content());
        });
    };
    CHECK(Scene(scrolls(tall), 270, 100).outOfReach().empty());
    CHECK(!Scene(scrolls(wide), 270, 100).outOfReach().empty());   // not in this direction
    std::printf("ok: what the window cuts off is found\n");
}

} // namespace

int main() {
    test_scene();
    test_nodes();
    test_popup_text_is_on_top();
    test_recorded_calls();
    test_canvas();
    test_time();
    test_errors();
    test_old_picture();
    test_out_of_reach();
    std::printf("Testing helper tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
