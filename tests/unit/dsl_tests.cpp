// Miune — headless tests for the expression-tree DSL (element.hpp).
//
// Verifies that the DSL front-end (no content lambdas, no ComposeScope
// parameter) produces exactly the same engine behavior as the classic API:
// targeted recomposition, keep() persistence, reconciliation/node reuse,
// conditional content, layout, input, and draw order.

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/checkbox.hpp"
#include "miune/core/number_field.hpp"
#include "miune/core/plot.hpp"
#include "miune/core/side_panel.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

// ---------------------------------------------------------------------------
// Minimal test framework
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

// ---------------------------------------------------------------------------
// Recording canvas: deterministic text metrics + recorded draw ops
// ---------------------------------------------------------------------------
struct RecordingCanvas : Canvas {
    std::vector<std::string> ops;
    int frames = 0;

    void beginFrame() override { ++frames; }
    void endFrame() override {}

    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }

    static std::string hex(Color c) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%02X%02X%02X", c.r, c.g, c.b);
        return buf;
    }

    void fillRect(const Rect& r, Color c) override {
        ops.push_back("fillRect " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " #" + hex(c));
    }
    void fillRoundedRect(const Rect& r, float rad, Color c) override {
        ops.push_back("fillRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad) +
                      " #" + hex(c));
    }
    void strokeRoundedRect(const Rect& r, float rad, float w, Color c) override {
        ops.push_back("strokeRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad) +
                      " w" + std::to_string((int)w) + " #" + hex(c));
    }
    void drawText(std::string_view text, const Font&, Color c, int x, int y) override {
        ops.push_back("text[" + std::string(text) + "]@" + std::to_string(x) +
                      "," + std::to_string(y) + " #" + hex(c));
    }
    void pushClip(const Rect& r) override {
        ops.push_back("clip " + std::to_string(r.x) + "," + std::to_string(r.y) +
                      " " + std::to_string(r.w) + "x" + std::to_string(r.h));
    }
    void popClip() override { ops.push_back("unclip"); }
};

// ---------------------------------------------------------------------------
// Tree walking helpers
// ---------------------------------------------------------------------------
template <typename F>
bool walkEntries(Group& g, F&& f) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (f(*e.node)) return true;
            if (e.node->contentGroup && walkEntries(*e.node->contentGroup, f)) return true;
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

static Node* findNode(Node& root, NodeKind kind) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == kind) { found = &n; return true; }
        return false;
    });
    return found;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// A container built from plain expressions lays out identically to the
// classic lambda API (same numbers as test_column_layout in core_tests).
static void test_dsl_basic_tree() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(10),
            Text("one"),
            Spacer(Modifier{}.size(0, 5)),
            Text("two")
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 300);
    comp.update();

    Node* root = comp.rootNode();
    CHECK(root != nullptr);
    CHECK(root->kind == NodeKind::Column);
    CHECK(root->bounds.w == 41);   // content 21 wide + padding 20
    CHECK(root->bounds.h == 53);   // content 33 tall + padding 20

    std::vector<Node*> texts;
    walkTree(*root, [&](Node& n) {
        if (n.kind == NodeKind::Text) texts.push_back(&n);
        return false;
    });
    CHECK(texts.size() == 2);
    if (texts.size() == 2) {
        CHECK(texts[0]->bounds.x == 10 && texts[0]->bounds.y == 10);   // "one"
        CHECK(texts[1]->bounds.x == 10 && texts[1]->bounds.y == 29);   // "two" (10+14+5)
    }
    std::printf("ok: DSL basic tree + layout\n");
}

// A state write must recompose only the section that read it —
// not parents or unrelated siblings.
static void test_dsl_targeted_recomposition() {
    int rootRuns = 0, aRuns = 0, bRuns = 0;
    auto a = State(0);
    auto b = State(0);

    auto sectionA = [&]() -> Element {
        ++aRuns;
        a.value();
        return Text("A");
    };
    auto sectionB = [&]() -> Element {
        ++bRuns;
        b.value();
        return Text("B");
    };

    Composer comp(elementRoot([&]() -> Element {
        ++rootRuns;
        return Column(
            sectionA,          // bare function in a child list -> auto group
            sectionB
        );
    }));
    comp.setViewport(400, 400);

    CHECK(comp.update() == true);            // first composition
    CHECK(rootRuns == 1 && aRuns == 1 && bRuns == 1);

    CHECK(comp.update() == false);           // nothing changed: no repaint
    CHECK(rootRuns == 1 && aRuns == 1 && bRuns == 1);

    a.set(1);
    CHECK(comp.needsRecompose());
    CHECK(comp.update() == true);
    CHECK(aRuns == 2 && bRuns == 1 && rootRuns == 1);  // only section A

    b.set(1);
    CHECK(comp.update() == true);
    CHECK(aRuns == 2 && bRuns == 2 && rootRuns == 1);  // only section B
    std::printf("ok: DSL targeted recomposition (A=%d B=%d root=%d)\n",
                aRuns, bRuns, rootRuns);
}

// Conditional content via `cond ? Section(fn) : Element::none()`.
static void test_dsl_conditional() {
    auto show = State(true);
    int visibleRuns = 0;

    auto visible = [&]() -> Element {
        ++visibleRuns;
        show.value();
        return Text("X");
    };

    Composer comp(elementRoot([&]() -> Element {
        return Column(
            show.value() ? Section(visible) : Element::none(),
            Text("tail")
        );
    }));
    comp.setViewport(200, 100);
    comp.update();
    CHECK(visibleRuns == 1);

    show.set(false);
    comp.update();                             // group deactivated
    CHECK(visibleRuns == 1);

    show.set(true);
    comp.update();                             // re-created cleanly
    CHECK(visibleRuns == 2);
    CHECK(comp.stats().nodeCount == 3);        // Column + "X" + "tail"
    std::printf("ok: DSL conditional composition (visibleRuns=%d)\n", visibleRuns);
}

// When a section and the parent that removes it are both dirty, the parent runs
// first and the section not at all, whichever was marked first. (Regression:
// groups ran in marking order, so a removed section ran once more after its
// condition had become false.)
static void test_dsl_parent_recomposes_first() {
    auto value = State(0);
    auto show = State(true);
    int sectionRuns = 0;
    bool ranWhileHidden = false;
    auto section = [&]() -> Element {
        ++sectionRuns;
        if (!show.value()) ranWhileHidden = true;
        return Text(std::to_string(value.value()));
    };
    Composer comp(elementRoot([&]() -> Element {
        return Column(show.value() ? Section(section) : Element::none());
    }));
    comp.update();
    CHECK(sectionRuns == 1);

    value.set(1);      // marks the section...
    show.set(false);   // ...and then the parent that removes it
    comp.update();
    CHECK(sectionRuns == 1);
    CHECK(!ranWhileHidden);
    std::printf("ok: DSL parent recomposes before its sections\n");
}

// keep() and watch() persist across recomposition of a section.
static void test_dsl_store() {
    int factoryCalls = 0;
    auto tick = State(0);
    State<int> captured;

    auto section = [&]() -> Element {
        tick.value();
        auto& v = keep<int>(keepResultOf([&] { ++factoryCalls; return 5; }).value());
        v = v + 1;
        captured = watch(100);
        return Text(std::to_string(v));
    };

    Composer comp(elementRoot([&]() -> Element {
        return Section(section);
    }));
    comp.setViewport(100, 100);

    comp.update();
    CHECK(factoryCalls == 1);

    tick.set(1);
    comp.update();
    CHECK(factoryCalls == 1);                 // slot reused, no re-construction
    CHECK(captured.value() == 100);

    tick.set(2);
    comp.update();
    CHECK(factoryCalls == 1);
    std::printf("ok: DSL keep persists across recomposition\n");
}

// Click callbacks work and the emitted node is reused across recomposition
// (interaction state preserved), exactly like the classic API.
static void test_dsl_click_and_reuse() {
    int clicks = 0;
    auto count = State(0);
    Composer comp(elementRoot([&]() -> Element {
        count.value();
        return Button("Go", Modifier{}.clickable([&] {
            ++clicks;
            count.set(count.value() + 1);
        }));
    }));
    comp.setViewport(200, 100);
    comp.update();

    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(btn != nullptr);
    const int cx = btn->bounds.x + btn->bounds.w / 2;
    const int cy = btn->bounds.y + btn->bounds.h / 2;

    comp.handleMouseDown(cx, cy);
    CHECK(btn->pressed == true);
    comp.handleMouseUp(cx, cy);
    CHECK(clicks == 1);

    Node* before = btn;
    comp.update();                            // recomposition after the write
    Node* after = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(after == before);                   // node REUSED, not re-created
    std::printf("ok: DSL click + node reuse (clicks=%d)\n", clicks);
}

// Regression: a press must survive a recomposition that happens WHILE the
// button is held down (e.g. an animation timer firing between mouse-down and
// mouse-up). Previously refreshHoverIfNeeded() cleared pressedNode_ on every
// recomposition, so clicks on a constantly-animating UI never fired.
static void test_click_survives_mid_press_recomposition() {
    int clicks = 0;
    auto count = State(0);
    auto tick = State(0);
    Composer comp(elementRoot([&]() -> Element {
        tick.value();
        return Button("Go", Modifier{}.clickable([&] {
            ++clicks;
            count.set(count.value() + 1);
        }));
    }));
    comp.setViewport(200, 100);
    comp.update();

    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    const int cx = btn->bounds.x + btn->bounds.w / 2;
    const int cy = btn->bounds.y + btn->bounds.h / 2;

    comp.handleMouseDown(cx, cy);
    CHECK(btn->pressed == true);

    // The button is still held when a recomposition runs (timer tick).
    tick.set(1);
    comp.update();
    CHECK(btn->pressed == true);              // press must NOT be cleared

    comp.handleMouseUp(cx, cy);
    CHECK(clicks == 1);                       // click must still fire
    CHECK(btn->pressed == false);
    std::printf("ok: click survives mid-press recomposition (clicks=%d)\n",
                clicks);
}

// Weighted children split the space left by the others by weight alone.
static void test_weight_ignores_content_size() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Row(Modifier{}.width(310),
                   Button("a much longer label", Modifier{}.weight(1)),
                   Spacer(Modifier{}.size(10, 10)),
                   Button("B", Modifier{}.weight(1)),
                   Button("C", Modifier{}.weight(1)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(800, 100);
    comp.update();
    auto* row = static_cast<RowNode*>(comp.rootNode());
    const auto& ch = row->flatChildren_;
    CHECK(row->bounds.w == 310);
    CHECK(ch[0]->bounds.w == 100 && ch[2]->bounds.w == 100 && ch[3]->bounds.w == 100);
    CHECK(ch[3]->bounds.right() == 310);
    std::printf("ok: weight ignores the content size\n");
}

// weight() distribution inside a DSL Row matches the classic numbers.
static void test_dsl_row_weight() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Row(
            Modifier{}.fillMaxWidth(),
            Button("A", Modifier{}.weight(1)),
            Button("B", Modifier{}.weight(1))
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 100);
    comp.update();

    Node* root = comp.rootNode();
    CHECK(root != nullptr);
    CHECK(root->bounds.w == 300);              // fillMaxWidth

    std::vector<Node*> buttons;
    walkTree(*root, [&](Node& n) {
        if (n.kind == NodeKind::Button) buttons.push_back(&n);
        return false;
    });
    CHECK(buttons.size() == 2);
    if (buttons.size() == 2) {
        CHECK(buttons[0]->bounds.w == 150);
        CHECK(buttons[1]->bounds.w == 150);
        CHECK(buttons[0]->bounds.x == 0);
        CHECK(buttons[1]->bounds.x == 150);
    }
    std::printf("ok: DSL row weight layout\n");
}

// fillMaxWidth(fraction) — a child fills a fraction of its parent's width
// (used by the progress-bar fill).
static void test_dsl_fill_fraction() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Box(
            Modifier{}.fillMaxWidth().height(10),
            Box(Modifier{}.fillMaxWidth(0.5f).height(10))
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 100);
    comp.update();

    Node* root = comp.rootNode();
    CHECK(root != nullptr);
    CHECK(root->bounds.w == 300);              // outer fills the viewport

    std::vector<Node*> boxes;
    walkTree(*root, [&](Node& n) {
        if (n.kind == NodeKind::Box) boxes.push_back(&n);
        return false;
    });
    CHECK(boxes.size() == 2);
    if (boxes.size() == 2) {
        CHECK(boxes[0]->bounds.w == 300);      // the track
        CHECK(boxes[1]->bounds.w == 150);      // the fill: half the track
        CHECK(boxes[1]->bounds.x == boxes[0]->bounds.x);   // left-aligned
    }
    std::printf("ok: DSL fillMaxWidth(fraction) layout\n");
}

// Reusable sections (functions returning Element, called multiple times).
static void test_dsl_reusable_sections() {
    RecordingCanvas cv;
    auto card = [](std::string_view cap, long long val) -> Element {
        return Box(
            Modifier{}.weight(1).background(Colors::surface).cornerRadius(10)
                      .border(Colors::border).padding(14, 10),
            Column(
                Text(std::to_string(val),
                     {.font = Font{"Segoe UI", 22, FontWeight::Bold}, .color = Colors::primary}),
                Text(cap, {.font = Font{"Segoe UI", 12}, .color = Colors::textSecondary})
            )
        );
    };
    Composer comp(elementRoot([&]() -> Element {
        return Row(
            Modifier{}.fillMaxWidth(),
            card("a", 1),
            Spacer(Modifier{}.size(8, 0)),
            card("b", 2)
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 100);
    comp.update();

    Node* root = comp.rootNode();
    CHECK(root != nullptr);
    std::vector<Node*> texts;
    walkTree(*root, [&](Node& n) {
        if (n.kind == NodeKind::Text) texts.push_back(&n);
        return false;
    });
    CHECK(texts.size() == 4);                 // 2 cards x 2 texts
    std::printf("ok: DSL reusable sections (texts=%zu)\n", texts.size());
}

// A bare zero-argument static function in a child list is auto-wrapped into
// its own recomposition group (== Section(fn)).
static Element BareStaticSection() {
    return Text("bare-static");
}

static void test_dsl_bare_static_function() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(4),
            BareStaticSection,          // bare function pointer -> auto group
            Text("tail")
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(200, 100);
    comp.update();

    CHECK(comp.stats().nodeCount == 3);   // Column + "bare-static" + "tail"
    std::printf("ok: DSL bare static section function\n");
}

// Section(fn, args...) — a parameterized section: fn and its args are
// captured by value (State handles share storage) and deferred into a group.
static void test_dsl_section_with_args() {
    int runs = 0;
    auto tick = State(0);
    auto section = [&](State<int> s) -> Element {
        ++runs;
        s.value();                       // read records a dep on this group
        return Text("X");
    };
    Composer comp(elementRoot([&]() -> Element {
        return Section(section, tick);
    }));
    comp.setViewport(200, 100);
    comp.update();
    CHECK(runs == 1);

    tick.set(1);
    comp.update();
    CHECK(runs == 2);                   // the parameterized section recomposed
    std::printf("ok: DSL Section(fn, args...) (runs=%d)\n", runs);
}

// A section can export its local state into an external sink; writes to the
// sink (e.g. from the window loop) recompose the section, because the State
// copies share the same storage.
static void test_dsl_state_sink_export() {
    int runs = 0;
    State<int> sink;
    auto section = [&](State<int>& out) -> Element {
        auto local = watch(0);
        out = local;                    // export: share storage with the sink
        ++runs;
        local.value();                   // read records a dep on this group
        return Text("X");
    };
    Composer comp(elementRoot([&]() -> Element {
        return Section(section, std::ref(sink));
    }));
    comp.setViewport(200, 100);
    comp.update();
    CHECK(runs == 1);

    sink = 5;                           // app-loop write through the sink
    comp.update();
    CHECK(runs == 2);                   // the section recomposed
    std::printf("ok: DSL state sink export (runs=%d)\n", runs);
}

// If(cond, then, else) conditional content: hides when false, chooses the
// else branch when given.
static void test_dsl_if_conditional() {
    auto show = State(true);
    Composer comp(elementRoot([&]() -> Element {
        return Column(
            Modifier{}.padding(4),
            If(show.value(), Text("yes")),
            If(show.value(), Text("then"), Text("else")),
            Text("tail")
        );
    }));
    comp.setViewport(200, 100);
    comp.update();

    const long long nOn = comp.stats().nodeCount;   // Column+yes+then+tail = 4
    CHECK(nOn == 4);

    show.set(false);
    comp.update();
    const long long nOff = comp.stats().nodeCount;  // Column+else+tail = 3
    CHECK(nOff == 3);
    std::printf("ok: DSL If conditional (nodes %lld -> %lld)\n", nOn, nOff);
}

// For(count, fn) and ForEach(range, key, fn) flatten into the container.
static void test_dsl_for_and_foreach() {
    RecordingCanvas cv;
    auto names = std::vector<std::string>{"a", "b", "c"};
    Composer comp(elementRoot([&]() -> Element {
        return Column(
            Modifier{}.padding(4),
            For(3, [](int i) -> Element {
                return Text("i" + std::to_string(i));
            }),
            ForEach(names, keyedBy(std::identity{}), [](const std::string& n) -> Element {
                return Text("s" + n);
            })
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 300);
    comp.update();

    // Column + 3 ("i0".."i2") + 3 ("sa".."sc") = 7 nodes
    CHECK(comp.stats().nodeCount == 7);
    std::printf("ok: DSL For / ForEach (nodes=%d)\n", comp.stats().nodeCount);
}

// Draw through the DSL produces the same draw order as the classic API.
static void test_dsl_draw() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(8),
            Box(
                Modifier{}.background(Colors::surface).cornerRadius(6)
                          .border(Colors::border).padding(8),
                Text("Hi")
            ),
            Button("Go")
        );
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    comp.draw(cv);

    CHECK(!cv.ops.empty());
    if (!cv.ops.empty()) {
        CHECK(cv.ops.front().rfind("fillRound", 0) == 0);  // card backdrop first
        bool sawText = false;
        for (auto& op : cv.ops) {
            if (op.rfind("text[Hi]", 0) == 0) { sawText = true; break; }
        }
        CHECK(sawText);
        CHECK(cv.ops.back().rfind("text[Go]", 0) == 0);    // button drawn last
    }
    std::printf("ok: DSL draw order (%zu ops)\n", cv.ops.size());
}

// elementRoot also accepts a pre-built or already-deferred Element (the form
// used by App({...}, root)). Both must materialize the same tree.
static void test_dsl_element_root() {
    RecordingCanvas cv;
    // Deferred root (like passing a section function to App).
    Composer comp(elementRoot(Section([]() -> Element {
        return Column(Modifier{}, Text("x"));
    })));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 300);
    comp.update();
    CHECK(comp.rootNode() != nullptr);
    CHECK(comp.rootNode()->kind == NodeKind::Column);
    CHECK(findNode(*comp.rootNode(), NodeKind::Text) != nullptr);

    // Pre-built root (like App(..., MainScreen()) with a static tree).
    RecordingCanvas cv2;
    Composer comp2(elementRoot(Column(Modifier{}, Text("y"))));
    comp2.setMeasureCanvas(&cv2);
    comp2.setViewport(300, 300);
    comp2.update();
    CHECK(comp2.rootNode() != nullptr);
    CHECK(comp2.rootNode()->kind == NodeKind::Column);
    CHECK(findNode(*comp2.rootNode(), NodeKind::Text) != nullptr);

    std::printf("ok: elementRoot(Element) deferred + pre-built\n");
}

// ---------------------------------------------------------------------------
// Title, and a Text with values in it
// ---------------------------------------------------------------------------
// A value that std::format cannot print is no value for a Text.
struct NotPrintable {};
template <typename V>
concept TextTakes = requires(const V& value) { Text("{}", value); };
static_assert(TextTakes<int>);
static_assert(TextTakes<std::string>);
static_assert(TextTakes<State<int>>);
static_assert(!TextTakes<NotPrintable>);
static_assert(!TextTakes<Font>);    // a font goes in TextOptions

// ---------------------------------------------------------------------------
// The order of arguments: what it shows, options, Modifier, children
// ---------------------------------------------------------------------------
using Panel = std::function<Element()>;
template <typename... Args>
concept Plots = requires(Args... args) { LinePlot(args...); };
static_assert(Plots<std::vector<PlotSeries>, PlotOptions, Modifier>);
static_assert(Plots<std::vector<PlotSeries>, Modifier>);
static_assert(!Plots<std::vector<PlotSeries>, Modifier, PlotOptions>);
template <typename... Args>
concept Slides = requires(Args... args) { Slider(args...); };
static_assert(Slides<State<float>, SliderOptions, Modifier>);
static_assert(Slides<State<float>, Modifier>);
static_assert(!Slides<State<float>, Modifier, SliderOptions>);
static_assert(Slides<State<double>, SliderOptions>);
static_assert(Slides<double, void (*)(double), SliderOptions, Modifier>);
static_assert(Slides<double, void (*)(double), Modifier>);
static_assert(!Slides<double>);
static_assert(!Slides<double, std::nullptr_t>);
template <typename... Args>
concept Shows = requires(Args... args) { Image(args...); };
static_assert(Shows<Bitmap, ContentScale, Modifier>);
static_assert(Shows<Bitmap, Modifier>);
static_assert(!Shows<Bitmap, Modifier, ContentScale>);
template <typename... Args>
concept Folds = requires(Args... args) { SidePanel(args...); };
static_assert(Folds<State<bool>, SidePanelOptions, Modifier, Panel>);
static_assert(Folds<State<bool>, SidePanelOptions, Panel>);
static_assert(!Folds<State<bool>, SidePanelOptions, Panel, Modifier>);
static_assert(Folds<State<bool>, SidePanelOptions, Element (*)(int), int>);
static_assert(!Folds<State<bool>, SidePanelOptions, Element (*)(int)>);
template <typename... Args>
concept Presses = requires(Args... args) { Button("Go", args...); };
static_assert(Presses<std::function<void()>, ButtonOptions, Modifier>);
static_assert(Presses<std::function<void()>, Modifier>);
static_assert(!Presses<std::function<void()>, Modifier, ButtonOptions>);
static_assert(!Presses<Modifier, Color>);
template <typename... Args>
concept Ticks = requires(Args... args) { Checkbox(args...); };
static_assert(Ticks<State<bool>, const char*, Modifier>);
static_assert(Ticks<bool, const char*, std::function<void(bool)>, Modifier>);
template <typename... Args>
concept Edits = requires(Args... args) { NumberField(args...); };
static_assert(Edits<State<double>, Modifier>);
static_assert(Edits<double, std::function<void(double)>, Modifier>);

static void test_title_and_format() {
    test::Scene scene(elementRoot([] {
        const std::string name = "{Miune}";
        return Column(Title("Device"), Title("Device {}", 3), Text("{:.1f} °C at {} V", 21.46, 12),
                      Text(name), Text("{} {}", name, true),
                      Text("{} times", watch(4)),
                      Text("{}", {.font = Font{"Segoe UI", 30}}));
    }));
    const auto* title = scene.canvas.findText("Device");
    CHECK(title != nullptr && title->font == Theme{}.titleFont);
    const auto* numbered = scene.canvas.findText("Device 3");
    CHECK(numbered != nullptr && numbered->font == Theme{}.titleFont);
    const auto* text = scene.canvas.findText("21.5 °C at 12 V");
    CHECK(text != nullptr && text->font == Theme{}.bodyFont);
    CHECK(scene.canvas.findText("{Miune}") != nullptr);
    CHECK(scene.canvas.findText("{Miune} true") != nullptr);
    CHECK(scene.canvas.findText("4 times") != nullptr);
    const auto* plain = scene.canvas.findText("{}");
    CHECK(plain != nullptr && plain->font == (Font{"Segoe UI", 30}));
    std::printf("ok: Title, and a Text with values in it\n");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    test_dsl_basic_tree();
    test_dsl_targeted_recomposition();
    test_dsl_conditional();
    test_dsl_parent_recomposes_first();
    test_dsl_store();
    test_dsl_click_and_reuse();
    test_click_survives_mid_press_recomposition();
    test_dsl_row_weight();
    test_weight_ignores_content_size();
    test_dsl_fill_fraction();
    test_dsl_reusable_sections();
    test_dsl_bare_static_function();
    test_dsl_section_with_args();
    test_dsl_state_sink_export();
    test_dsl_if_conditional();
    test_dsl_for_and_foreach();
    test_dsl_draw();
    test_dsl_element_root();
    test_title_and_format();

    std::printf("\nDSL tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
