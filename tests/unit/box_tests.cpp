// Miune — tests for Box: children stacked over each other, each in its own
// place, with the top one getting the pointer first.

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

const Node* keyed(const Scene& s, const char* key) {
    for (const Node* n : s.nodes())
        if (n->key == key) return n;
    return nullptr;
}

// Each Alignment puts a 20x10 child in its place in a 100x60 Box.
void test_alignments() {
    struct Case {
        Alignment a;
        int x, y;
    };
    const Case cases[] = {
        {Alignment::TopStart, 0, 0},
        {Alignment::TopCenter, 40, 0},
        {Alignment::TopEnd, 80, 0},
        {Alignment::CenterStart, 0, 25},
        {Alignment::Center, 40, 25},
        {Alignment::CenterEnd, 80, 25},
        {Alignment::BottomStart, 0, 50},
        {Alignment::BottomCenter, 40, 50},
        {Alignment::BottomEnd, 80, 50},
    };
    for (const Case& c : cases) {
        Scene s(elementRoot([a = c.a]() -> Element {
            return Box(Modifier{}.size(100, 60),
                       Spacer(Modifier{}.size(20, 10).align(a).key("child")));
        }));
        const Node* n = keyed(s, "child");
        CHECK(n && n->bounds.x == c.x && n->bounds.y == c.y);
    }
    // The single-axis align still means both axes in a Box.
    Scene s(elementRoot([]() -> Element {
        return Box(Modifier{}.size(100, 60),
                   Spacer(Modifier{}.size(20, 10).align(Modifier::Align::End).key("child")));
    }));
    const Node* n = keyed(s, "child");
    CHECK(n && n->bounds.x == 80 && n->bounds.y == 50);
    std::printf("ok: each alignment places a child in a Box\n");
}

// In a Row, only the vertical part of an Alignment counts; in a Column, only
// the horizontal one.
void test_alignment_in_row_and_column() {
    Scene row(elementRoot([]() -> Element {
        return Row(Modifier{}.size(100, 60),
                   Spacer(Modifier{}.size(20, 10).align(Alignment::BottomEnd).key("child")));
    }));
    const Node* r = keyed(row, "child");
    CHECK(r && r->bounds.x == 0 && r->bounds.y == 50);
    Scene col(elementRoot([]() -> Element {
        return Column(Modifier{}.size(100, 60),
                      Spacer(Modifier{}.size(20, 10).align(Alignment::BottomEnd).key("child")));
    }));
    const Node* c = keyed(col, "child");
    CHECK(c && c->bounds.x == 80 && c->bounds.y == 0);
    std::printf("ok: a Row and a Column use their cross part of an Alignment\n");
}

// A button in the corner of a weighted chart: the chart fills its share, the
// button sits on it in the corner, and each gets its own clicks.
void test_overlay_on_a_weighted_element() {
    State<int> chartClicks = mutableStateOf(0);
    State<int> buttonClicks = mutableStateOf(0);
    Scene s(
        elementRoot([chartClicks, buttonClicks]() -> Element {
            return Row(
                Modifier{}.fillMaxWidth().fillMaxHeight(),
                Spacer(Modifier{}.size(100, 10)),
                Box(Modifier{}.weight(1).fillMaxHeight().key("box"),
                    DrawArea(Modifier{}.fillMaxWidth().fillMaxHeight().key("chart").pointerInput(
                                 [chartClicks](const PointerEvent& e) {
                                     if (e.type == PointerEventType::Click)
                                         chartClicks = chartClicks.get() + 1;
                                     return true;
                                 }),
                             [](DrawScope&) {}),
                    Button("Grid",
                           Modifier{}
                               .size(60, 30)
                               .align(Alignment::TopEnd)
                               .key("grid")
                               .clickable(
                                   [buttonClicks] { buttonClicks = buttonClicks.get() + 1; }))));
        }),
        400,
        300);
    const Node* box = keyed(s, "box");
    const Node* chart = keyed(s, "chart");
    const Node* grid = keyed(s, "grid");
    CHECK(box && box->bounds.x == 100 && box->bounds.w == 300 && box->bounds.h == 300);
    CHECK(chart && chart->bounds.x == 100 && chart->bounds.w == 300 && chart->bounds.h == 300);
    CHECK(grid && grid->bounds.x == 340 && grid->bounds.y == 0);
    s.click(370, 15); // on the button
    s.frame();
    CHECK(buttonClicks.get() == 1 && chartClicks.get() == 0);
    s.click(200, 150); // beside it, on the chart
    s.frame();
    CHECK(buttonClicks.get() == 1 && chartClicks.get() == 1);
    std::printf("ok: an overlay on a weighted element takes its own clicks\n");
}

// A child that fills the width or the height ends where its parent's padding
// begins, whatever gives the parent its size.
void test_filling_children_stay_inside() {
    const auto fits = [](Modifier parentSize, const char* what) {
        const auto check = [what](Composer::RootFn root) {
            Scene s(std::move(root), 400, 300);
            const Node* parent = keyed(s, "parent");
            const Node* child = keyed(s, "child");
            CHECK(parent && child);
            if (!parent || !child) {
                return;
            }
            const Rect room = parent->innerBounds();
            const bool inside =
                child->bounds.x >= room.x && child->bounds.right() <= room.right() &&
                child->bounds.y >= room.y && child->bounds.bottom() <= room.bottom();
            CHECK(inside && child->bounds.w == room.w);
            if (!inside) {
                std::printf("  %s: child %d x %d in %d x %d\n",
                            what,
                            child->bounds.w,
                            child->bounds.h,
                            room.w,
                            room.h);
            }
        };
        const Modifier parent = parentSize.padding(10).key("parent");
        const Modifier child = Modifier{}.fillMaxWidth().fillMaxHeight().key("child");
        check(elementRoot([=]() -> Element { return Box(parent, Spacer(child)); }));
        check(elementRoot([=]() -> Element { return Column(parent, Spacer(child)); }));
        check(elementRoot([=]() -> Element { return Row(parent, Spacer(child)); }));
        check(elementRoot([=]() -> Element {
            return ScrollColumn(parent, Spacer(Modifier{}.fillMaxWidth().height(20).key("child")));
        }));
        check(elementRoot([=]() -> Element {
            return LazyColumn(parent, 1, 20, [](int) {
                return Box(Modifier{}.fillMaxWidth(),
                           Spacer(Modifier{}.fillMaxWidth().key("child")));
            });
        }));
    };
    fits(Modifier{}.fillMaxWidth().fillMaxHeight(), "all of the room");
    fits(Modifier{}.fillMaxWidth(0.5f).fillMaxHeight(), "half of the width");
    fits(Modifier{}.size(200, 100), "a size");
    fits(Modifier{}.size(900, 700), "a size larger than the room");
    fits(Modifier{}.size(200, 100).fillMaxWidth(0.25f), "a size, and part of the width");
    std::printf("ok: a child that fills its parent stays inside of it\n");
}

} // namespace

int main() {
    test_alignments();
    test_alignment_in_row_and_column();
    test_overlay_on_a_weighted_element();
    test_filling_children_stay_inside();
    std::printf("Box tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
