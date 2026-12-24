// Miune — headless tests for Modifier::cursor and Composer::cursor().
//
// The pointer is the one of the topmost element under the mouse, or of the
// element around it. While a button is held it stays the one of the element
// it was pressed on.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/checkbox.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"

using namespace miune;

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

struct Scene {
    Composer comp;
    explicit Scene(Composer::RootFn root) : comp(std::move(root)) {
        comp.setViewport(400, 300);
        comp.update();
    }
    // The pointer after the mouse moved to (x, y).
    Cursor at(int x, int y) {
        comp.handleMouseMove(x, y);
        comp.update();
        return comp.cursor();
    }
};

static void test_nothing_set() {
    Scene s(elementRoot([]() -> Element {
        return Column(Text("Hello"), Button("OK"));
    }));
    CHECK(s.comp.cursor() == Cursor::Default);   // the mouse was never in
    CHECK(s.at(5, 5) == Cursor::Default);
    CHECK(s.at(10, 30) == Cursor::Default);
    std::printf("ok: no pointer set\n");
}

static void test_checkbox() {
    State<bool> on = mutableStateOf(false);
    Scene s(elementRoot([on]() -> Element {
        return Column(Checkbox(on, "Show", {}, Modifier{}.size(100, 30)),
                      Checkbox(on, "Show", {}, Modifier{}.size(100, 30).cursor(Cursor::Hand)));
    }));
    CHECK(s.at(9, 15) == Cursor::Default);   // the box
    CHECK(s.at(40, 15) == Cursor::Default);  // the label
    CHECK(s.at(9, 45) == Cursor::Hand);      // set on the checkbox
    std::printf("ok: a checkbox shows the arrow\n");
}

static void test_own_and_inherited() {
    Scene s(elementRoot([]() -> Element {
        return Column(
            Box(Modifier{}.size(100, 100).cursor(Cursor::Crosshair),
                Button("A", Modifier{}.size(40, 20)),
                Box(Modifier{}.size(40, 50).padding(0, 30, 0, 0),
                    Button("B", Modifier{}.size(30, 20).cursor(Cursor::Hand)))),
            Box(Modifier{}.size(50, 50)));
    }));
    CHECK(s.at(90, 90) == Cursor::Crosshair);   // the box itself
    CHECK(s.at(5, 5) == Cursor::Crosshair);     // button A sets none
    CHECK(s.at(5, 35) == Cursor::Hand);         // button B sets its own
    CHECK(s.at(5, 120) == Cursor::Default);     // the plain box below
    CHECK(s.at(300, 5) == Cursor::Default);     // nothing there
    s.at(90, 90);
    s.comp.handleMouseLeave();
    CHECK(s.comp.cursor() == Cursor::Default);   // out of the window
    std::printf("ok: own and inherited pointers\n");
}

static void test_topmost_wins() {
    // A Box stacks its children: the button lies on top of the drawing.
    Scene s(elementRoot([]() -> Element {
        return Box(Modifier{}.size(200, 200),
                   DrawArea(Modifier{}.size(200, 200).cursor(Cursor::Grab),
                            [](DrawScope&) {}),
                   Button("Reset", Modifier{}.size(60, 30).clickable([] {})));
    }));
    CHECK(s.at(150, 150) == Cursor::Grab);
    CHECK(s.at(10, 10) == Cursor::Default);   // the button covers the drawing
    std::printf("ok: the topmost element decides\n");
}

static void test_text_fields() {
    auto text = mutableStateOf(std::string("abc"));
    Scene s(elementRoot([text]() -> Element {
        return Row(Column(TextField(text, Modifier{}.width(150)),
                          TextArea(text, Modifier{}.size(150, 60))),
                   TextField(text, Modifier{}.width(150).cursor(Cursor::Arrow)));
    }));
    CHECK(s.at(10, 10) == Cursor::Text);
    CHECK(s.at(10, 60) == Cursor::Text);
    CHECK(s.at(160, 10) == Cursor::Arrow);   // set on the field
    std::printf("ok: text fields show the I-beam\n");
}

static void test_held() {
    auto dragging = mutableStateOf(false);
    Scene s(elementRoot([dragging]() -> Element {
        return Row(DrawArea(Modifier{}
                                .size(100, 100)
                                .cursor(dragging ? Cursor::Grabbing : Cursor::Grab)
                                .pointerInput([dragging](const PointerEvent& e) {
                                    if (e.type == PointerEventType::Press) dragging = true;
                                    if (e.type == PointerEventType::Release) dragging = false;
                                }),
                            [](DrawScope&) {}),
                   Box(Modifier{}.size(100, 100).cursor(Cursor::Crosshair)));
    }));
    CHECK(s.at(50, 50) == Cursor::Grab);
    s.comp.handleMouseDown(50, 50);
    s.comp.update();
    CHECK(s.comp.cursor() == Cursor::Grabbing);   // the press changed it
    CHECK(s.at(150, 50) == Cursor::Grabbing);     // over the other box: still held
    CHECK(s.at(500, 500) == Cursor::Grabbing);    // out of the window too
    s.comp.handleMouseUp(150, 50);
    s.comp.update();
    CHECK(s.at(150, 50) == Cursor::Crosshair);    // released: the box under it
    CHECK(s.at(50, 50) == Cursor::Grab);

    // A press on nothing holds no pointer either.
    s.at(300, 250);
    s.comp.handleMouseDown(300, 250);
    CHECK(s.at(150, 50) == Cursor::Default);
    s.comp.handleMouseUp(150, 50);
    CHECK(s.at(150, 50) == Cursor::Crosshair);

    // The right button on an element without pointerInput holds nothing.
    s.comp.handleMouseDown(150, 50, PointerButton::Right);
    CHECK(s.at(50, 50) == Cursor::Grab);
    s.comp.handleMouseUp(50, 50, PointerButton::Right);

    // A cancelled press lets go as well.
    s.comp.handleMouseDown(50, 50);
    s.comp.update();
    s.comp.handleMouseCancel();
    s.comp.update();
    CHECK(s.at(150, 50) == Cursor::Crosshair);
    std::printf("ok: the pressed element keeps the pointer\n");
}

static void test_text_selection_drag() {
    auto text = mutableStateOf(std::string("some text"));
    Scene s(elementRoot([text]() -> Element {
        return Column(TextField(text, Modifier{}.width(150)),
                      Box(Modifier{}.size(100, 100).cursor(Cursor::Crosshair)));
    }));
    s.at(10, 10);
    s.comp.handleMouseDown(10, 10);
    CHECK(s.at(20, 80) == Cursor::Text);   // selecting past the field
    s.comp.handleMouseUp(20, 80);
    CHECK(s.at(20, 80) == Cursor::Crosshair);
    std::printf("ok: selecting text keeps the I-beam\n");
}

static void test_changes_without_moving() {
    auto busy = mutableStateOf(false);
    Scene s(elementRoot([busy]() -> Element {
        return Box(Modifier{}.size(100, 100).cursor(busy ? Cursor::Wait : Cursor::Arrow));
    }));
    CHECK(s.at(50, 50) == Cursor::Arrow);
    busy = true;
    s.comp.update();
    CHECK(s.comp.cursor() == Cursor::Wait);
    std::printf("ok: a recomposition changes the pointer\n");
}

static void test_removed_while_held() {
    auto shown = mutableStateOf(true);
    Scene s(elementRoot([shown]() -> Element {
        if (!shown) return Box(Modifier{}.size(10, 10));
        return Box(Modifier{}.size(100, 100).cursor(Cursor::Move).pointerInput(
            [shown](const PointerEvent& e) {
                if (e.type == PointerEventType::Drag) shown = false;
            }));
    }));
    CHECK(s.at(50, 50) == Cursor::Move);
    s.comp.handleMouseDown(50, 50);
    s.comp.handleMouseMove(80, 80);   // the drag removes the element
    s.comp.update();
    CHECK(s.comp.cursor() == Cursor::Move);   // kept until the release
    s.comp.handleMouseUp(80, 80);
    CHECK(s.at(80, 80) == Cursor::Default);
    std::printf("ok: an element removed while pressed\n");
}

static void test_scroll() {
    auto text = mutableStateOf(std::string("x"));
    Scene s(elementRoot([text]() -> Element {
        std::vector<Element> rows;
        for (int i = 0; i < 10; ++i)
            rows.push_back(Box(Modifier{}.size(200, 40).cursor(Cursor::Hand)));
        return Column(ScrollColumn(Modifier{}.size(200, 100), std::move(rows)),
                      Box(Modifier{}.size(200, 100).cursor(Cursor::Crosshair)));
    }));
    CHECK(s.at(50, 50) == Cursor::Hand);
    CHECK(s.at(196, 10) == Cursor::Arrow);       // on the scrollbar
    CHECK(s.at(50, 150) == Cursor::Crosshair);   // rows scrolled out are not here
    std::printf("ok: scroll viewports and scrollbars\n");
}

static void test_popup() {
    auto pick = mutableStateOf(0);
    Scene s(elementRoot([pick]() -> Element {
        return Column(Dropdown(pick, {"One", "Two", "Three"}, Modifier{}.width(150)),
                      Box(Modifier{}.size(300, 200).cursor(Cursor::Crosshair)));
    }));
    CHECK(s.at(100, 100) == Cursor::Crosshair);
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseUp(10, 10);
    s.comp.update();
    CHECK(s.comp.popupNode() != nullptr);
    CHECK(s.at(300, 250) == Cursor::Default);   // the window waits for the popup
    CHECK(s.at(20, 50) == Cursor::Default);     // its list
    std::printf("ok: an open popup\n");
}

static void test_classic_api() {
    Composer comp([](ComposeScope& sc) {
        Box(sc, Modifier{}.size(100, 100).cursor(Cursor::ResizeHorizontal), [](ComposeScope&) {});
    });
    comp.setViewport(200, 200);
    comp.update();
    comp.handleMouseMove(10, 10);
    CHECK(comp.cursor() == Cursor::ResizeHorizontal);
    std::printf("ok: classic API\n");
}

} // namespace

int main() {
    test_nothing_set();
    test_checkbox();
    test_own_and_inherited();
    test_topmost_wins();
    test_text_fields();
    test_held();
    test_text_selection_drag();
    test_changes_without_moving();
    test_removed_while_held();
    test_scroll();
    test_popup();
    test_classic_api();
    std::printf("Cursor tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
