// Miune — dirty-region invalidation tests.
//
// The Composer accumulates a "damaged" region per frame (union of the areas
// that changed: recomposed groups' subtrees, hover/focus/press, scroll
// viewports). The host clips its redraw to that region instead of repainting
// the whole window. These tests assert the region is SMALL and CORRECT:
//
//   - a button click damages only its card, not the whole viewport;
//   - a section-localized state change does not damage sibling sections;
//   - removing conditional content damages the removed node's old area;
//   - scrolling a container damages exactly its viewport;
//   - a theme flip (whole-screen) damages everything;
//   - an element that another one moves is damaged where it was and where it is;
//   - every widget is damaged as far as it draws, whatever the input;
//   - damage is consumed per frame (a no-op frame produces none).

#include <cstdio>
#include <string>
#include <vector>

#include "miune/miune.hpp"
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

struct HeadlessCanvas : Canvas {
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
};

template <typename F>
bool walkEntries(Group& g, F&& f) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (f(*e.node)) return true;
            if (e.node->contentGroup && walkEntries(*e.node->contentGroup, f))
                return true;
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            if (walkEntries(*e.group, f)) return true;
        }
    }
    return false;
}
template <typename F>
bool walkTree(Node& root, F&& f) {
    if (f(root)) return true;
    if (root.contentGroup) return walkEntries(*root.contentGroup, f);
    return false;
}

Node* findNode(Node& root, NodeKind kind) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == kind) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

int area(const Rect& r) { return r.w * r.h; }
bool contains(const Rect& outer, const Rect& inner) {
    return inner.x >= outer.x && inner.y >= outer.y &&
           inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

// ---- test UI: two independent cards in a Row ----

inline Element CardA() {
    auto count = watch(0);
    return Column(
        Modifier{}.width(160).background(Colors::surface).padding(8),
        Text("A: " + std::to_string(count)),
        Button("+1", Modifier{}.width(120).clickable(
                         [count]() mutable { count = count + 1; })));
}

inline Element CardB() {
    return Column(Modifier{}.width(160).background(Colors::surface).padding(8),
                  Text("B card"),
                  Button("B", Modifier{}.width(120)));
}

inline Element TwoCards() {
    return Row(Modifier{}.fillMaxWidth().padding(16), CardA, CardB);
}

// ---- 1. a button click damages only its card ----
static void test_click_damages_only_own_card() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element { return TwoCards(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    // consume the initial full damage
    Rect d;
    comp.takeDirtyRegion(d);

    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(btn != nullptr);
    if (!btn) return;
    const int cx = btn->bounds.x + btn->bounds.w / 2;
    const int cy = btn->bounds.y + btn->bounds.h / 2;
    comp.handleMouseDown(cx, cy);
    comp.handleMouseUp(cx, cy);
    comp.update();

    CHECK(comp.takeDirtyRegion(d));
    CHECK(contains(d, btn->bounds));                    // the button is covered
    CHECK(area(d) * 2 < 400 * 300);                     // much smaller than the
                                                        // whole viewport
    Node* b = findNode(*comp.rootNode(), NodeKind::Button);
    // CardB's subtree must NOT be damaged: its node bounds are disjoint.
    bool bDamaged = false;
    if (b) {
        // find the "B" button (the one whose bounds differ) and any text in B
        walkTree(*comp.rootNode(), [&](Node& n) {
            if (n.kind == NodeKind::Text &&
                static_cast<TextNode&>(n).text.find("B card") != std::string::npos) {
                if (d.intersects(n.bounds)) bDamaged = true;
            }
            return false;
        });
    }
    CHECK(!bDamaged);
    std::printf("ok: click damages only its card (region %dx%d@%d,%d)\n",
                d.w, d.h, d.x, d.y);
}

// ---- 2. a no-op frame produces no damage and no repaint ----
static void test_noop_frame_no_damage() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element { return TwoCards(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Rect d;
    comp.takeDirtyRegion(d);
    const bool repaint = comp.update();
    CHECK(!repaint);
    CHECK(!comp.takeDirtyRegion(d));
    std::printf("ok: a no-op frame requests no repaint and no damage\n");
}

// ---- 3. removing conditional content damages its old area ----
static void test_removed_content_damages_old_bounds() {
    HeadlessCanvas cv;
    State<bool> show = State(true);
    Composer comp(elementRoot([show]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().padding(16),
            If(show, Box(Modifier{}.size(120, 60).background(Colors::primary))),
            Button("go", Modifier{}.clickable([show]() mutable { show = !show; })));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Rect d;
    comp.takeDirtyRegion(d);

    Node* box = findNode(*comp.rootNode(), NodeKind::Box);
    CHECK(box != nullptr);
    if (!box) return;
    const Rect oldBox = box->bounds;
    show = false;
    comp.update();
    CHECK(comp.takeDirtyRegion(d));
    CHECK(contains(d, oldBox));   // the removed box's old area is repaired
    std::printf("ok: removed content damages its old bounds (region %dx%d)\n",
                d.w, d.h);
}

// ---- 4. scrolling damages exactly the container's viewport ----
static void test_scroll_damages_viewport() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().padding(16),
            ScrollColumn(Modifier{}.fillMaxWidth().height(60),
                         Text("x"), Text("x"), Text("x"), Text("x"),
                         Text("x"), Text("x")));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Rect d;
    comp.takeDirtyRegion(d);

    Node* sc = findNode(*comp.rootNode(), NodeKind::ScrollColumn);
    CHECK(sc != nullptr);
    if (!sc) return;
    comp.handleMouseWheel(sc->bounds.x + 10, sc->bounds.y + 10, -1);
    comp.update();
    CHECK(comp.takeDirtyRegion(d));
    CHECK(contains(d, sc->bounds));          // the whole viewport is covered
    CHECK(area(d) <= area(sc->bounds) * 2);  // and nothing far beyond it
    std::printf("ok: scroll damages the container viewport (region %dx%d)\n",
                d.w, d.h);
}

// ---- 5. a whole-screen change (theme flip) damages everything ----
static void test_theme_flip_damages_everything() {
    HeadlessCanvas cv;
    State<bool> dark = State(false);
    Composer comp(elementRoot([dark]() -> Element {
        return WithTheme(
            dark ? Theme::Dark() : Theme::Light(),
            // A full-bleed themed background covers the viewport (like the
            // demo's MainScreen), so a theme flip must damage all of it.
            [] {
                return Column(Modifier{}.fillMaxWidth().fillMaxHeight()
                                  .background(currentTheme().background)
                                  .padding(16),
                              Text("hello"), Button("go"));
            });
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Rect d;
    comp.takeDirtyRegion(d);
    dark = true;
    comp.update();
    // The root read `dark`, so the whole screen recomposes: either the
    // region covers the viewport or the composer demands a full repaint.
    bool full = !comp.takeDirtyRegion(d);
    CHECK(full || (area(d) >= 400 * 300 * 4 / 5));
    std::printf("ok: theme flip damages the whole screen (full=%d region=%dx%d)\n",
                full, d.w, d.h);
}

// ---- 6. a section that grows moves its neighbours, whose sections do not run ----
static void test_moved_neighbours_are_drawn_again() {
    static int below = 0;   // how often the neighbour ran
    below = 0;
    const State<bool> open(false);
    Composer comp(elementRoot([open] {
        return Column(Section([open] {
                          return Column(Box(Modifier{}.size(200, 20)),
                                        If(open, Box(Modifier{}.size(200, 40))));
                      }),
                      Section([] {
                          ++below;
                          return Box(Modifier{}.key("below").size(200, 30).background(
                              Colors::primary));
                      }));
    }));
    HeadlessCanvas cv;
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Rect d;
    comp.takeDirtyRegion(d);
    for (const bool opens : {true, false}) {
        open = opens;
        comp.update();
        CHECK(comp.takeDirtyRegion(d));
        CHECK(contains(d, Rect{0, 20, 200, 30}));   // where it is while closed
        CHECK(contains(d, Rect{0, 60, 200, 30}));   // ... and while open
        CHECK(d.bottom() <= 92);                    // no more than that
    }
    CHECK(below == 1);
    std::printf("ok: a neighbour that moves is drawn again at both places\n");
}

// ---- 7. every widget, through Tab, hover, press and click, at each place ----
// test::Scene compares each frame with the one before.
static void test_every_widget_is_drawn_again() {
    const State<bool> on(false);
    const State<bool> open(false);
    const State<float> level(0.f);
    const State<int> choice(0);
    const State<int> tab(0);
    const State<std::string> name(std::string("Name"));
    const State<double> speed(12.5);
    const State<int> width(100);
    test::Scene scene(
        elementRoot([=] {
            return ScrollColumn(
                Modifier{}.fillMaxWidth().fillMaxHeight().padding(20),
                Section([open] {
                    return Column(Button("Open", [open] { open = !open; }),
                                  If(open, Box(Modifier{}.size(80, 30).border(Colors::primary, 6))),
                                  Dialog(open, {.title = "Sure?"}, Text("Really"),
                                         DialogButton("Yes")));
                }),
                Section([on] { return Checkbox(on, "Checkbox"); }),
                Section([on] { return Switch(on); }),
                Section([level] { return Slider(level, Modifier{}.width(150)); }),
                Section([choice] { return Dropdown(choice, {"alpha", "beta"}); }),
                Section([choice] { return RadioGroup(choice, {"one", "two"}); }),
                Section([choice] { return SegmentedButtons(choice, {"left", "right"}); }),
                Section([name] { return TextField(name, Modifier{}.width(150)); }),
                Section([name] { return TextArea(name, Modifier{}.size(150, 50)); }),
                Section([speed] { return NumberField(speed, {.min = 0, .max = 30}); }),
                Section([on] { return MenuButton("Menu", {MenuItem("Flip", on)}); }),
                Section([on] { return MenuBar(Menu("File", {MenuItem("Flip", on)})); }),
                Section([width] {
                    return SplitRow(Modifier{}.fillMaxWidth().height(60),
                                    Pane(width, Text("left")), Pane(Text("right")));
                }),
                Section([] {
                    return LazyColumn(100, 20, Modifier{}.fillMaxWidth().height(60),
                                      [](int i) { return Button(std::to_string(i)); });
                }),
                Text("The end"));
        }),
        400, 300);
    const auto step = [&](const auto& input) {
        input();
        scene.frame();
        scene.advance(700);   // carets, tooltips
    };
    for (int round = 0; round < 60; ++round) {
        step([&] { scene.composer.handleKeyDown({.key = Key::Tab}); });
        const Key keys[] = {Key::Space, Key::Down, Key::Enter, Key::Right, Key::Escape};
        for (const Key key : keys) {
            step([&] { scene.composer.handleKeyDown({.key = key}); });
        }
    }
    for (int scroll = 0; scroll < 12; ++scroll) {
        for (int y = 5; y < 300; y += 14) {
            for (const int x : {24, 60, 120, 385}) {
                step([&] { scene.composer.handleMouseMove(x, y); });
                step([&] { scene.composer.handleMouseDown(x, y); });
                step([&] { scene.composer.handleMouseUp(x, y); });
                step([&] { scene.composer.handleKeyDown({.key = Key::Escape}); });
            }
        }
        step([&] { scene.composer.handleMouseWheel(200, 5, -1); });
    }
    CHECK(scene.errors.empty());
    std::printf("ok: every widget is drawn again as a whole (%d errors)\n",
                static_cast<int>(scene.errors.size()));
}

// ---- 8. widgets in less room than they need draw nothing beside themselves ----
static void test_too_little_room() {
    const State<std::string> name(std::string("Name"));
    const State<std::string> note(std::string("one\ntwo\nthree"));
    const State<float> level(0.f);
    const State<int> choice(0);
    test::Scene scene(elementRoot([name, note, level, choice]() -> Element {
                          const auto around = Modifier{}.padding(20, 4);
                          return Column(
                              Box(around, TextField(name, Modifier{}.key("narrow").width(4))),
                              Box(around, TextField(name, Modifier{}.key("nothing").width(0))),
                              Box(around, TextArea(note, Modifier{}.key("low").size(120, 18))),
                              Box(around, Slider(level, Modifier{}.key("slider").width(6))),
                              Box(around, ScrollColumn(Modifier{}.padding(0, 8).height(8),
                                                       Text("not to be seen"))),
                              Dropdown(choice, {"a", "b", "c"}, Modifier{}.key("list")));
                      }),
                      400,
                      400);
    for (const auto& drawn : test::detail::drawnCalls(scene.canvas.calls, {400, 400})) {
        CHECK(drawn.call.text != "not to be seen");
    }
    for (int step = 0; step < 12; ++step) {
        scene.composer.handleKeyDown(Key::Tab);
        scene.frame();
        scene.composer.handleKeyDown(Key::Down);
        scene.frame();
        scene.composer.markDamage(Rect{0, 0, 1, 1});   // a frame for something else
        scene.frame();
    }
    // The wheel over a list that has no more to show leaves the marked option alone.
    scene.click(*scene.node("list"));
    scene.frame();
    const Rect box = scene.node("list")->bounds;
    scene.composer.handleMouseMove(box.x + 20, box.bottom() + 20);
    scene.composer.handleKeyDown(Key::End);
    scene.frame();
    scene.composer.handleMouseWheel(box.x + 20, box.bottom() + 20, -1);
    scene.composer.markDamage(Rect{0, 0, 1, 1});
    scene.frame();
    CHECK(scene.errors.empty());
    std::printf("ok: widgets with too little room draw nothing beside themselves\n");
}

} // namespace

int main() {
    test_click_damages_only_own_card();
    test_noop_frame_no_damage();
    test_removed_content_damages_old_bounds();
    test_scroll_damages_viewport();
    test_theme_flip_damages_everything();
    test_moved_neighbours_are_drawn_again();
    test_every_widget_is_drawn_again();
    test_too_little_room();
    std::printf("Dirty-region tests: %d passed, %d failed\n",
                g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
