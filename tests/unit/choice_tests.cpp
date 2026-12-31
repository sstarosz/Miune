// Miune — headless tests for Dropdown, SegmentedButtons, RadioGroup and TabRow, and for
// the popup support of the Composer behind the dropdown.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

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

// Texts are 7 wide per character and 14 high.
struct RecordingCanvas : Canvas {
    std::vector<std::string> texts;
    int clipDepth = 0;
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override { ++clipDepth; }
    void popClip() override { --clipDepth; }
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view t, const Font&, Color, int, int) override {
        texts.emplace_back(t);
    }
};

struct Scene {
    RecordingCanvas cv;
    Composer comp;
    std::vector<std::string> errors;

    explicit Scene(Composer::RootFn root, int w = 400, int h = 300) : comp(std::move(root)) {
        comp.setErrorHandler([this](const std::string& e) { errors.push_back(e); });
        comp.setMeasureCanvas(&cv);
        comp.setViewport(w, h);
        frame();
    }
    ~Scene() { CHECK(errors.empty()); }
    // One host frame: what was drawn, as " a b c", or "idle".
    std::string frame() {
        if (!comp.update()) return "idle";
        cv.texts.clear();
        comp.draw(cv);
        CHECK(cv.clipDepth == 0);
        std::string s;
        for (const std::string& t : cv.texts) s += " " + t;
        return s;
    }
    void click(int x, int y) {
        comp.handleMouseMove(x, y);
        comp.handleMouseDown(x, y);
        comp.handleMouseUp(x, y);
    }
    Rect dirty() {
        Rect r;
        return comp.takeDirtyRegion(r) ? r : Rect{};
    }
};

std::vector<std::string> numbers(int n) {
    std::vector<std::string> v;
    for (int i = 0; i < n; ++i) v.push_back(std::to_string(i));
    return v;
}

// ---------------------------------------------------------------------------

void test_segmented_buttons() {
    State<int> sel = State(0);
    // Three segments of 100, 26 high.
    Scene s(elementRoot([sel]() -> Element {
        return SegmentedButtons(sel, {"a", "b", "c"}, Modifier{}.width(300));
    }));
    CHECK(s.comp.rootNode()->bounds.h == 26);
    s.click(150, 10);
    CHECK(sel.value() == 1);
    s.click(299, 25);
    CHECK(sel.value() == 2);
    s.click(150, 40); // below it
    CHECK(sel.value() == 2);
    // Pressed on one, released on another or outside: no choice.
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseUp(150, 10);
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseUp(10, 100);
    CHECK(sel.value() == 2);
    std::printf("ok: segmented buttons take clicks\n");
}

void test_radio_group() {
    State<int> sel = State(-1); // none
    Scene s(elementRoot([sel]() -> Element {
        return RadioGroup(sel, {"one", "two", "three"}, Modifier{}.padding(10));
    }));
    CHECK(s.comp.rootNode()->bounds.h == 20 + 3 * 26);
    s.click(60, 10 + 26 + 5); // the label counts too
    CHECK(sel.value() == 1);
    s.click(15, 10 + 2 * 26 + 5);
    CHECK(sel.value() == 2);
    s.click(15, 5); // the padding
    CHECK(sel.value() == 2);
    std::printf("ok: radio group takes clicks\n");
}

void test_keyboard() {
    for (int kind = 0; kind < 3; ++kind) { // a closed dropdown is the same
        State<int> sel = State(-1);
        Scene s(elementRoot([sel, kind]() -> Element {
            const std::vector<std::string> o = {"a", "b", "c"};
            return kind == 0   ? SegmentedButtons(sel, o)
                   : kind == 1 ? RadioGroup(sel, o)
                               : Dropdown(sel, o);
        }));
        s.comp.handleKeyDown(Key::Down); // not focused
        CHECK(sel.value() == -1);
        s.comp.handleKeyDown(Key::Tab);
        CHECK(s.comp.focusedNode() == s.comp.rootNode() && sel.value() == -1);
        const std::pair<Key, int> steps[] = {{Key::Down, 0},
                                             {Key::Right, 1},
                                             {Key::Down, 2},
                                             {Key::Down, 2},
                                             {Key::Left, 1},
                                             {Key::Home, 0},
                                             {Key::Up, 0},
                                             {Key::End, 2}};
        for (auto [key, expected] : steps) {
            s.comp.handleKeyDown(key);
            CHECK(sel.value() == expected);
        }
    }
    std::printf("ok: keyboard selects\n");
}

// A dropdown at 0,0 (26 high) with the rows of its list at 32, 58, 84, ... and
// a button below, which the list covers.
struct Form {
    State<int> sel = State(0);
    State<int> clicks = State(0);
    Scene s{elementRoot([sel = sel, clicks = clicks]() -> Element {
        return Column(Dropdown(sel, {"a", "b", "c"}, Modifier{}.width(100)),
                      Button("under", Modifier{}.clickable([clicks] { clicks = clicks + 1; })));
    })};
};

void test_dropdown_mouse() {
    Form f;
    Scene& s = f.s;
    s.dirty();
    CHECK(s.frame() == "idle");
    s.click(50, 10);
    CHECK(s.comp.popupNode() != nullptr);
    CHECK(s.frame() == " a under a b c"); // the list on top
    CHECK(s.dirty().bottom() >= 28 + 3 * 26 + 8);
    s.click(50, 40 + 26); // "b", over the button
    CHECK(f.sel.value() == 1 && f.clicks.value() == 0);
    CHECK(s.comp.popupNode() == nullptr);
    CHECK(s.frame() == " b under");
    CHECK(s.dirty().bottom() >= 28 + 3 * 26 + 8); // what was under the list
    s.click(50, 40);                              // the button again
    CHECK(f.clicks.value() == 1);
    std::printf("ok: dropdown with the mouse\n");
}

void test_dropdown_closes() {
    Form f;
    Scene& s = f.s;
    s.click(50, 10);
    s.click(50, 10); // on the box: closes, and does not open again
    CHECK(s.comp.popupNode() == nullptr && f.sel.value() == 0);
    s.click(50, 10);
    s.click(300, 200); // beside it
    CHECK(s.comp.popupNode() == nullptr && f.sel.value() == 0);
    s.click(50, 10);
    s.comp.handleMouseDown(50, 10 + 60, PointerButton::Right); // in the list: nothing
    s.comp.handleMouseUp(50, 10 + 60, PointerButton::Right);
    CHECK(s.comp.popupNode() != nullptr && f.sel.value() == 0);
    s.comp.handleKeyDown(Key::Escape); // the list first, the focus stays
    CHECK(s.comp.popupNode() == nullptr && s.comp.focusedNode() != nullptr);
    s.comp.handleKeyDown(Key::Enter);
    CHECK(s.comp.popupNode() != nullptr);
    s.comp.handleKeyDown(Key::Tab); // on to the button
    CHECK(s.comp.popupNode() == nullptr && f.sel.value() == 0);
    // A press in the list that is released outside of it.
    s.click(50, 10);
    s.comp.handleMouseDown(50, 66);
    s.comp.handleMouseUp(300, 66);
    CHECK(s.comp.popupNode() != nullptr && f.sel.value() == 0);
    std::printf("ok: what closes a dropdown\n");
}

void test_dropdown_keyboard() {
    Form f;
    Scene& s = f.s;
    s.comp.handleMouseMove(50, 66); // at rest where the list will open
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Space);
    CHECK(s.comp.popupNode() != nullptr);
    s.comp.handleKeyDown(Key::Down);
    s.comp.handleKeyDown(Key::Down);
    CHECK(f.sel.value() == 0); // only marked
    f.clicks = 5;            // a recomposition in between
    s.frame();
    s.comp.handleKeyDown(Key::Enter);
    CHECK(f.sel.value() == 2 && s.comp.popupNode() == nullptr);
    CHECK(f.clicks.value() == 5);
    std::printf("ok: dropdown with the keyboard\n");
}

void test_popup_owns_the_mouse() {
    int moves = 0, wheels = 0;
    State<int> sel = State(0);
    Scene s(elementRoot([&, sel]() -> Element {
        return Column(Dropdown(sel, numbers(3)),
                      DrawArea(Modifier{}.size(300, 200).pointerInput([&](const PointerEvent& e) {
                          moves += e.type == PointerEventType::Move;
                          wheels += e.type == PointerEventType::Wheel;
                      }),
                               [](DrawScope&) {}));
    }));
    s.comp.handleMouseMove(200, 100);
    CHECK(moves == 1);
    s.click(10, 10);
    s.comp.handleMouseMove(200, 100);
    s.comp.handleMouseWheel(200, 100, 1.f);
    CHECK(moves == 1 && wheels == 0);
    s.comp.handleKeyDown(Key::Escape);
    s.comp.handleMouseMove(201, 100);
    s.comp.handleMouseWheel(200, 100, 1.f);
    CHECK(moves == 2 && wheels == 1);
    std::printf("ok: nothing below an open list reacts\n");
}

void test_long_list() {
    State<int> sel = State(50);
    Scene s(elementRoot(
        [sel]() -> Element { return Dropdown(sel, numbers(100), Modifier{}.width(100)); }));
    s.click(50, 10);
    // Eight rows, the selected one among them. Rows begin at 32.
    CHECK(s.frame() == " 50 43 44 45 46 47 48 49 50");
    s.comp.handleMouseMove(50, 40);
    s.comp.handleMouseWheel(50, 40, -1000.f);
    CHECK(s.frame() == " 50 92 93 94 95 96 97 98 99");
    s.comp.handleKeyDown(Key::Home);
    CHECK(s.frame() == " 50 0 1 2 3 4 5 6 7");
    // The scrollbar: pulled to the end, it neither selects nor closes.
    s.comp.handleMouseMove(95, 40);
    s.comp.handleMouseDown(95, 40);
    s.comp.handleMouseMove(60, 1000);
    s.comp.handleMouseUp(60, 100);
    CHECK(s.frame() == " 50 92 93 94 95 96 97 98 99");
    CHECK(s.comp.popupNode() != nullptr && sel.value() == 50);
    s.click(50, 40);
    CHECK(sel.value() == 92);
    std::printf("ok: a long list scrolls\n");
}

// Where the list goes: above when there is more room, always in the window, and
// not cut off by a scroll container.
void test_placement() {
    State<int> sel = State(0);
    Scene s(elementRoot([sel]() -> Element {
                return Column(Spacer(Modifier{}.size(10, 100)),
                              ScrollColumn(Modifier{}.height(30), Dropdown(sel, numbers(3))));
            }),
            60,
            140);
    s.click(5, 110);
    CHECK(s.frame() == " 0 0 1 2");
    s.click(20, 98 - 4 - 5); // the last row, above the box
    CHECK(sel.value() == 2);
    Scene tiny(elementRoot([sel]() -> Element { return Dropdown(sel, numbers(30)); }), 12, 9);
    tiny.click(5, 5);
    tiny.frame();
    std::printf("ok: placement of the list\n");
}

// The options change, or the dropdown goes away, while the list is open.
void test_changes_while_open() {
    State<int> n = State(5), sel = State(4);
    Scene s(elementRoot([n, sel]() -> Element {
        return Column(Text("t"), If(n >= 0, Dropdown(sel, numbers(n))));
    }));
    s.click(10, 20);
    CHECK(s.frame() == " t 4 0 1 2 3 4");
    n = 2;
    CHECK(s.frame() == " t 0 1");     // 4 is no option any more
    s.comp.handleKeyDown(Key::Enter); // nothing marked
    CHECK(sel.value() == 4 && s.comp.popupNode() == nullptr);
    s.comp.handleKeyDown(Key::Enter);
    s.frame();
    s.dirty();
    n = 0;
    s.frame();
    CHECK(s.comp.popupNode() == nullptr);
    s.comp.handleKeyDown(Key::Enter); // no options: nothing to open
    s.comp.handleKeyDown(Key::Down);
    CHECK(s.comp.popupNode() == nullptr && sel.value() == 4);
    n = 3;
    s.frame();
    s.click(10, 20);
    CHECK(s.comp.popupNode() != nullptr);
    s.comp.handleMouseDown(10, 50);
    s.dirty();
    n = -1;
    CHECK(s.frame() == " t");
    CHECK(s.comp.popupNode() == nullptr);
    CHECK(s.dirty().bottom() > 100); // where the list was
    s.comp.handleMouseUp(10, 50);
    std::printf("ok: changes while the list is open\n");
}

void test_hover_repaints() {
    State<int> sel = State(0);
    Scene s(elementRoot([sel]() -> Element {
        return SegmentedButtons(sel, {"a", "b", "c"}, Modifier{}.width(300));
    }));
    s.comp.handleMouseMove(110, 10);
    CHECK(s.frame() != "idle");
    s.comp.handleMouseMove(120, 10);
    CHECK(s.frame() == "idle"); // still on "b"
    s.comp.handleMouseMove(210, 10);
    CHECK(s.frame() != "idle");
    std::printf("ok: only a new option under the mouse repaints\n");
}

// The app keeps the index: a choice only calls back, and what is shown follows
// the index that is passed.
void test_controlled() {
    State<int> current = State(0); // what the app reports
    std::vector<int> asked;
    Scene s(elementRoot([&asked, current]() -> Element {
        return Column(Dropdown(
            current.value(),
            {"a", "b", "c"},
            [&asked](int i) { asked.push_back(i); },
            Modifier{}.width(100)));
    }));
    s.click(50, 10);
    s.frame();
    s.click(50, 40 + 26); // "b"
    CHECK((asked == std::vector<int>{1}) && s.comp.popupNode() == nullptr);
    CHECK(s.frame() == " a"); // the app has not taken it over
    current = 2;
    CHECK(s.frame() == " c");
    s.comp.handleKeyDown(Key::End); // already selected
    CHECK((asked == std::vector<int>{1}));
    s.comp.handleKeyDown(Key::Home);
    CHECK((asked == std::vector<int>{1, 0}));
    std::printf("ok: a controlled choice calls back and shows what it is given\n");
}

void test_controlled_widgets() {
    for (int kind = 0; kind < 3; ++kind) {
        std::vector<int> asked;
        Scene s(elementRoot([&asked, kind]() -> Element {
            const std::vector<std::string> o = {"a", "b", "c"};
            const auto fn = [&asked](int i) { asked.push_back(i); };
            return kind == 0   ? SegmentedButtons(-1, o, fn)
                   : kind == 1 ? RadioGroup(-1, o, fn)
                               : Dropdown(-1, o, fn);
        }));
        s.comp.handleKeyDown(Key::Tab);
        s.comp.handleKeyDown(Key::End);
        CHECK((asked == std::vector<int>{2}));
    }
    // Without a callback it only shows.
    Scene s([](ComposeScope& c) { SegmentedButtons(c, 1, {"a", "b"}, nullptr); });
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Home);
    CHECK(s.frame() != "idle");
    std::printf("ok: each widget can be controlled\n");
}

enum class Page { map, dynamics, log };

void test_tab_row() {
    State<Page> page = State(Page::map);
    // Tabs as wide as their titles plus 32: 53, 88, 53; 34 high. The row fills
    // the 400 wide window.
    Scene s(elementRoot([page]() -> Element {
        return TabRow(page,
                      Tab(Page::map, "Map"),
                      Tab(Page::dynamics, "Dynamics"),
                      Tab(Page::log, "Log"));
    }));
    const Node* row = s.comp.rootNode();
    CHECK(row->bounds.w == 400 && row->bounds.h == 34);
    s.click(60, 10);
    CHECK(page.value() == Page::dynamics);
    s.click(150, 33);
    CHECK(page.value() == Page::log);
    s.click(300, 10); // the row past the last tab
    CHECK(page.value() == Page::log);
    s.comp.handleKeyDown(Key::Home);
    CHECK(page.value() == Page::map);
    s.comp.handleKeyDown(Key::Right);
    CHECK(page.value() == Page::dynamics);
    CHECK(s.frame() == " Map Dynamics Log");
    std::printf("ok: tab row takes clicks and keys\n");
}

int g_mapBuilds = 0;
Element MapView() {
    ++g_mapBuilds;
    return Text("the map");
}

// Each tab shows its view below the row, only the selected one is built, and
// a view with weight(1) fills what is left.
void test_tabs() {
    State<Page> page = State(Page::map);
    Rect drawn{};
    test::Scene s(
        elementRoot([&]() -> Element {
            return Tabs(page, Tab(Page::map, "Map", MapView), Tab(Page::dynamics, "Dynamics", [&] {
                            return DrawArea(Modifier{}.fillMaxWidth().weight(1), [&](DrawScope& d) {
                                drawn = {0, 0, d.width(), d.height()};
                            });
                        }));
        }),
        400,
        300);
    CHECK(s.canvas.findText("the map"));
    CHECK(g_mapBuilds == 1);
    CHECK(drawn.w == 0); // not built
    CHECK(s.clickText("Dynamics"));
    CHECK(page.value() == Page::dynamics);
    s.frame();
    CHECK(!s.canvas.findText("the map"));
    CHECK(drawn.w == 400 && drawn.h == 300 - 34);
    CHECK(g_mapBuilds == 1);
    CHECK(s.clickText("Map"));
    s.frame();
    CHECK(s.canvas.findText("the map"));
    CHECK(s.errors.empty());
    std::printf("ok: tabs switch views\n");
}

Element Harbour(const std::string& name, int ships, State<int> clicks) {
    return Button(name + " " + std::to_string(ships) + "/" + std::to_string(clicks),
                  [clicks] { ++clicks; });
}

// A view gets its own copy of what follows it, and a State as the state itself.
void test_tabs_with_arguments() {
    const State<Page> page(Page::map);
    const State<int> clicks(0);
    test::Scene s(elementRoot([page, clicks]() -> Element {
                      std::string name = "Gdynia";   // gone when the view is built
                      return Tabs(page,
                                  Tab(Page::map, "Map", Harbour, name, 3, clicks),
                                  Tab(Page::log, std::string("Log"), Harbour, "Hel", 1, clicks));
                  }),
                  400,
                  300);
    CHECK(s.clickText("Gdynia 3/0"));
    s.frame();
    CHECK(s.canvas.findText("Gdynia 3/1"));
    CHECK(s.clickText("Log"));
    s.frame();
    CHECK(s.canvas.findText("Hel 1/1"));
    CHECK(s.errors.empty());
    std::printf("ok: a tab passes arguments to its view\n");
}

// The app keeps the selection; any comparable value works.
void test_tabs_controlled() {
    State<std::string> shown = State(std::string("b")); // the app's
    test::Scene s(elementRoot([&]() -> Element {
                      return Tabs(
                          shown.value(),
                          [&](std::string v) { shown = std::move(v); },
                          Tab(std::string("a"), "First", [] { return Text("first view"); }),
                          Tab(std::string("b"), "Second", [] { return Text("second view"); }));
                  }),
                  400,
                  300);
    CHECK(s.canvas.findText("second view"));
    CHECK(s.clickText("First"));
    CHECK(shown.value() == "a");
    s.frame();
    CHECK(s.canvas.findText("first view"));
    CHECK(!s.canvas.findText("second view"));
    std::printf("ok: tabs with a selection the app keeps\n");
}

enum class Scale { real, ten, fastest };

// Options name their values: a click writes the value, not an index.
void test_typed_options() {
    State<Scale> scale = State(Scale::ten);
    Scene s(elementRoot([scale]() -> Element {
        return SegmentedButtons(scale,
                                Modifier{}.width(300),
                                Option(Scale::real, "x1"),
                                Option(Scale::ten, "x10"),
                                Option(Scale::fastest, "max"));
    }));
    s.click(250, 10);
    CHECK(scale.value() == Scale::fastest);
    s.comp.handleKeyDown(Key::Home);
    CHECK(scale.value() == Scale::real);
    // A value not among the options selects none: the arrows start from the first.
    State<int> n = State(7);
    Scene none(elementRoot([n]() -> Element {
        return RadioGroup(n, Option(1, "one"), Option(2, "two"));
    }));
    none.comp.handleKeyDown(Key::Tab);
    none.comp.handleKeyDown(Key::End);
    CHECK(n.value() == 2);
    std::printf("ok: typed options write their values\n");
}

struct Item {
    int id;
    std::string name;
};

// From a list: each item's value and label, without a second list of names.
void test_choice_from_a_list() {
    const std::vector<Item> items = {{10, "Alpha"}, {20, "Bravo"}, {30, "Charlie"}};
    State<int> id = State(20);
    Scene s(elementRoot([id, &items]() -> Element {
        return Column(Dropdown(id, items, &Item::id, &Item::name, Modifier{}.width(100)));
    }));
    CHECK(s.frame() == "idle");
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::End);
    CHECK(id.value() == 30);
    CHECK(s.frame() == " Charlie");
    // The items are the values themselves.
    const std::vector<std::string> units = {"m/s", "km/h", "kn"};
    State<std::string> unit = State(std::string("kn"));
    Scene u(elementRoot([unit, &units]() -> Element {
        return SegmentedButtons(unit, units, [](const std::string& v) { return v; },
                                Modifier{}.width(300));
    }));
    u.click(150, 10);
    CHECK(unit.value() == "km/h");
    // Controlled: the app keeps the value and is told about a choice.
    std::vector<int> asked;
    Scene c(elementRoot([&asked, &items]() -> Element {
        return SegmentedButtons(10, [&asked](int v) { asked.push_back(v); }, items, &Item::id,
                                &Item::name, Modifier{}.width(300));
    }));
    c.click(250, 10);
    CHECK((asked == std::vector<int>{30}));
    std::printf("ok: a choice from a list of items\n");
}

void test_classic_api() {
    State<int> sel = State(1);
    Scene s([sel](ComposeScope& c) {
        Column(c, Modifier{}, [sel](ComposeScope& cc) {
            Dropdown(cc, sel, {"a", "b"});
            SegmentedButtons(cc, sel, {"c", "d"});
            RadioGroup(cc, sel, {"e", "f"});
        });
    });
    sel = 0;
    CHECK(s.frame() == " a c d e f");
    std::printf("ok: classic API\n");
}

} // namespace

int main() {
    test_segmented_buttons();
    test_radio_group();
    test_keyboard();
    test_dropdown_mouse();
    test_dropdown_closes();
    test_dropdown_keyboard();
    test_popup_owns_the_mouse();
    test_long_list();
    test_placement();
    test_changes_while_open();
    test_hover_repaints();
    test_controlled();
    test_controlled_widgets();
    test_tab_row();
    test_tabs();
    test_tabs_with_arguments();
    test_tabs_controlled();
    test_typed_options();
    test_choice_from_a_list();
    test_classic_api();
    std::printf("Choice tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
