// Miune — headless tests for the core engine (state, recomposition,
// reconciliation, layout, input, drawing). No window or GPU required.

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/store.hpp"
#include "miune/core/widgets.hpp"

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

static std::vector<Node*> collectNodes(Node& root) {
    std::vector<Node*> out;
    walkTree(root, [&](Node& n) { out.push_back(&n); return false; });
    return out;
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

static void test_state_basics() {
    auto st = mutableStateOf(0);
    CHECK(st.value() == 0);
    st.set(42);
    CHECK(st.value() == 42);
    auto str = mutableStateOf(std::string("hello"));
    str.set("world");
    CHECK(str.value() == "world");
    std::printf("ok: state basics\n");
}

// State<T> handle: implicit reads and assignment writes sugar, with the
// classic ->get()/->set() style still working.
static void test_state_handle_syntax() {
    auto n = mutableStateOf(0);
    int v = n;                      // implicit read (no ->get())
    CHECK(v == 0);
    n = 42;                         // assignment write (no ->set())
    CHECK(n == 42);                 // implicit read again
    CHECK(n.value() == 42);          // classic style still works
    n = n + 1;                      // read + write through the handle
    CHECK(n == 43);
    n.set(7);
    CHECK(n == 7);
    auto flag = mutableStateOf(true);
    bool b = flag;                  // implicit bool read
    CHECK(b == true);
    std::printf("ok: State handle implicit read/assign\n");
}

// Targeted recomposition: a state write must recompose only the group(s)
// that read it — not parents or unrelated siblings.
static void test_targeted_recomposition() {
    int rootRuns = 0, aRuns = 0, bRuns = 0;
    auto a = mutableStateOf(0);
    auto b = mutableStateOf(0);

    Composer comp([&](ComposeScope& s) {
        ++rootRuns;
        Column(s, [&] {
            s.section([&] {
                ++aRuns;
                a.value();
                Text(s, "A");
            });
            s.section([&] {
                ++bRuns;
                b.value();
                Text(s, "B");
            });
        });
    });
    comp.setViewport(400, 400);

    CHECK(comp.update() == true);            // first composition
    CHECK(rootRuns == 1 && aRuns == 1 && bRuns == 1);

    CHECK(comp.update() == false);           // nothing changed: no repaint
    CHECK(rootRuns == 1 && aRuns == 1 && bRuns == 1);

    a.set(1);
    CHECK(comp.needsRecompose());
    CHECK(comp.update() == true);
    CHECK(aRuns == 2 && bRuns == 1 && rootRuns == 1);  // only A recomposed

    b.set(1);
    CHECK(comp.update() == true);
    CHECK(aRuns == 2 && bRuns == 2 && rootRuns == 1);  // only B recomposed
    std::printf("ok: targeted recomposition (A=%d B=%d root=%d)\n",
                aRuns, bRuns, rootRuns);
}

static void test_store_persistence() {
    int factoryCalls = 0;
    auto tick = mutableStateOf(0);
    State<int> captured;

    Composer comp([&](ComposeScope&) {
        tick.value();
        auto& v = store<int>(storeResultOf([&] { ++factoryCalls; return 5; }).value());
        v = v + 1;
        captured = watch(100);
    });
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
    std::printf("ok: store persists across recomposition\n");
}

static void test_conditional_composition() {
    auto show = mutableStateOf(true);
    int visibleRuns = 0;

    Composer comp([&](ComposeScope& s) {
        if (show.value()) {
            s.section([&] {
                ++visibleRuns;
                Text(s, "X");
            });
        }
        Text(s, "tail");
    });
    comp.setViewport(200, 100);
    comp.update();
    CHECK(visibleRuns == 1);

    show.set(false);
    comp.update();                             // group deactivated
    CHECK(visibleRuns == 1);

    show.set(true);
    comp.update();                             // re-created cleanly
    CHECK(visibleRuns == 2);
    CHECK(comp.stats().nodeCount == 2);        // "X" + "tail"
    std::printf("ok: conditional composition (visibleRuns=%d)\n", visibleRuns);
}

static void test_column_layout() {
    RecordingCanvas cv;
    Composer comp([&](ComposeScope& s) {
        Column(s, Modifier{}.padding(10), [&] {
            Text(s, "one");
            Spacer(s, Modifier{}.size(0, 5));
            Text(s, "two");
        });
    });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 300);
    comp.update();

    Node* root = comp.rootNode();
    CHECK(root != nullptr);
    CHECK(root->kind == NodeKind::Column);
    // column: content 21x33 + padding 10 -> 41x53
    CHECK(root->bounds.w == 41);
    CHECK(root->bounds.h == 53);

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
    std::printf("ok: column layout\n");
}

static void test_row_weight() {
    RecordingCanvas cv;
    Composer comp([&](ComposeScope& s) {
        Row(s, Modifier{}.fillMaxWidth(), [&] {
            Button(s, "A", Modifier{}.weight(1));
            Button(s, "B", Modifier{}.weight(1));
        });
    });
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
        // each: text 7px + 24 = 31 base; extra = 300 - 62 = 238; /2 each -> 119
        CHECK(buttons[0]->bounds.w == 150);
        CHECK(buttons[1]->bounds.w == 150);
        CHECK(buttons[0]->bounds.x == 0);
        CHECK(buttons[1]->bounds.x == 150);
    }
    std::printf("ok: row weight layout\n");
}

static void test_button_size() {
    RecordingCanvas cv;
    Composer comp([&](ComposeScope& s) {
        Button(s, "Click");
    });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(200, 100);
    comp.update();
    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(btn != nullptr);
    if (btn) {
        // "Click" = 5*7=35 wide, 14 tall -> +24/+12 => 59x26
        CHECK(btn->bounds.w == 59);
        CHECK(btn->bounds.h == 26);
    }
    std::printf("ok: button sizing\n");
}

static void test_input_click_and_hover() {
    int clicks = 0;
    auto count = mutableStateOf(0);
    Composer comp([&](ComposeScope& s) {
        count.value();
        Button(s, "Go", Modifier{}.clickable([&] {
            ++clicks;
            count.set(count.value() + 1);
        }));
    });
    comp.setViewport(200, 100);
    comp.update();

    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(btn != nullptr);
    const int cx = btn->bounds.x + btn->bounds.w / 2;
    const int cy = btn->bounds.y + btn->bounds.h / 2;

    // hover
    comp.handleMouseMove(cx, cy);
    CHECK(btn->hovered == true);
    comp.handleMouseMove(100, 100);          // away from the button
    CHECK(btn->hovered == false);

    // press + release inside -> click
    comp.handleMouseDown(cx, cy);
    CHECK(btn->pressed == true);
    comp.handleMouseUp(cx, cy);
    CHECK(clicks == 1);
    CHECK(btn->pressed == false);

    // recomposition after the state write: node must be REUSED (same pointer),
    // and hover state preserved.
    Node* before = btn;
    comp.update();
    Node* after = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(after == before);

    // release outside does not click
    comp.handleMouseDown(cx, cy);
    comp.handleMouseUp(100, 100);
    CHECK(clicks == 1);
    std::printf("ok: input click/hover (clicks=%d)\n", clicks);
}

static void test_draw_order() {
    RecordingCanvas cv;
    Composer comp([&](ComposeScope& s) {
        Column(s, Modifier{}.padding(8), [&] {
            Box(s, Modifier{}.background(Colors::surface).cornerRadius(6)
                            .border(Colors::border).padding(8), [&] {
                Text(s, "Hi");
            });
            Button(s, "Go");
        });
    });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    comp.draw(cv);

    CHECK(!cv.ops.empty());
    if (!cv.ops.empty()) {
        // first op must be the card backdrop fill (draw order: parent first)
        CHECK(cv.ops.front().rfind("fillRound", 0) == 0);
        bool sawText = false;
        for (auto& op : cv.ops) {
            if (op.rfind("text[Hi]", 0) == 0) { sawText = true; break; }
        }
        CHECK(sawText);
        // card border drawn after its text
        size_t textIdx = cv.ops.size();
        size_t borderIdx = cv.ops.size();
        for (size_t i = 0; i < cv.ops.size(); ++i) {
            if (cv.ops[i].rfind("text[Hi]", 0) == 0 && textIdx == cv.ops.size()) textIdx = i;
            if (cv.ops[i].rfind("strokeRound", 0) == 0 && borderIdx == cv.ops.size()) borderIdx = i;
        }
        CHECK(textIdx < borderIdx);
        // button drawn after the card content
        CHECK(cv.ops.back().rfind("text[Go]", 0) == 0);
    }
    std::printf("ok: draw order (%zu ops)\n", cv.ops.size());
}

static void test_spacer_and_modifier_size() {
    RecordingCanvas cv;
    Composer comp([&](ComposeScope& s) {
        Column(s, [&] {
            Spacer(s, Modifier{}.size(12, 24));
            Text(s, "x", Font{}, Colors::text, Modifier{}.size(50, 20));
        });
    });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(200, 100);
    comp.update();

    std::vector<Node*> nodes = collectNodes(*comp.rootNode());
    CHECK(nodes.size() == 3);   // column + spacer + text
    bool foundSpacer = false, foundText = false;
    for (auto* n : nodes) {
        if (n->kind == NodeKind::Spacer) {
            foundSpacer = n->bounds.w == 12 && n->bounds.h == 24;
        }
        if (n->kind == NodeKind::Text) {
            foundText = n->bounds.w == 50 && n->bounds.h == 20;
        }
    }
    CHECK(foundSpacer);
    CHECK(foundText);
    std::printf("ok: spacer + fixed size\n");
}

static void test_clickable_region_stack() {
    // A clickable node in front of another: top-most (later) wins.
    int front = 0, back = 0;
    Composer comp([&](ComposeScope& s) {
        Box(s, Modifier{}.size(100, 100), [&] {
            Box(s, Modifier{}.size(100, 100).clickable([&] { ++back; }));
            Box(s, Modifier{}.size(100, 100).clickable([&] { ++front; }));
        });
    });
    comp.setViewport(200, 200);
    comp.update();
    comp.handleMouseDown(50, 50);
    comp.handleMouseUp(50, 50);
    CHECK(back == 0);
    CHECK(front == 1);
    std::printf("ok: hit-test stacking\n");
}

static void test_reuse_preserves_interaction() {
    // Pressed visual state must survive a recomposition (node reuse).
    auto n = mutableStateOf(0);
    Composer comp([&](ComposeScope& s) {
        n.value();
        Button(s, "X", Modifier{}.clickable([&] { n.set(n.value() + 1); }));
    });
    comp.setViewport(200, 100);
    comp.update();
    Node* btn = findNode(*comp.rootNode(), NodeKind::Button);
    const int cx = btn->bounds.x + btn->bounds.w / 2;
    const int cy = btn->bounds.y + btn->bounds.h / 2;
    comp.handleMouseDown(cx, cy);
    CHECK(btn->pressed == true);
    comp.handleMouseUp(cx, cy);
    comp.update();   // recompose after click
    Node* btn2 = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(btn2 == btn);                 // same object (reused)
    CHECK(btn2->pressed == false);
    std::printf("ok: node reuse preserves identity\n");
}

static void test_state_not_read_outside_composition() {
    // Reading state outside composition must not crash and returns value.
    auto st = mutableStateOf(7);
    CHECK(st.value() == 7);
    st.set(8);
    CHECK(st.value() == 8);
    std::printf("ok: state outside composition\n");
}

// A group is subscribed to what it read in its LAST run only.
static void test_unread_state_unsubscribes() {
    auto useB = mutableStateOf(true);
    auto b = mutableStateOf(0);
    int runs = 0;
    Composer comp([&](ComposeScope& s) {
        ++runs;
        Text(s, useB.value() ? std::to_string(b.value()) : std::string("off"));
    });
    comp.update();
    b.set(1);
    comp.update();
    CHECK(runs == 2);                   // subscribed while it reads b
    useB.set(false);
    comp.update();
    CHECK(runs == 3);
    b.set(2);
    CHECK(comp.update() == false);      // no longer read: nothing to do
    CHECK(runs == 3);
    useB.set(true);
    comp.update();
    b.set(3);
    comp.update();
    CHECK(runs == 5);                   // subscribed again
    std::printf("ok: unread state unsubscribes\n");
}

// States and Composers may die in either order. (Regression: writing a state
// after its Composer was gone was a use-after-free; the ASan jobs catch it.)
static void test_state_and_composer_lifetimes() {
    auto st = mutableStateOf(0);
    auto makeComposer = [&st] {
        return std::make_unique<Composer>([st](ComposeScope& s) {
            Text(s, std::to_string(st.value()));
        });
    };
    auto first = makeComposer();
    auto second = makeComposer();
    first->update();
    second->update();
    first.reset();
    st.set(1);                         // must reach only the live Composer
    CHECK(second->update() == true);
    second.reset();
    st.set(2);
    CHECK(st.value() == 2);

    // The other way around: a state that dies while a group still lists it.
    auto tick = mutableStateOf(0);
    Composer comp([&tick](ComposeScope& s) {
        auto local = mutableStateOf(7);   // gone when the body returns
        Text(s, std::to_string(tick.value() + local.value()));
    });
    comp.update();
    tick.set(1);
    CHECK(comp.update() == true);
    std::printf("ok: state and composer lifetimes\n");
}

// Backends key their GPU copies by contentId(), so it must follow the pixels.
static void test_image_content_id() {
    Bitmap a(1, 1, {1, 2, 3, 4});
    const Bitmap copy = a;
    CHECK(copy.contentId() == a.contentId());
    a.rgba()[0] = 9;
    CHECK(copy.contentId() != a.contentId());
    const auto edited = a.contentId();
    a = Bitmap(1, 1, {1, 2, 3, 4});      // same object, new content
    CHECK(a.contentId() != edited);
    std::printf("ok: image content id\n");
}

// A State is a handle: writing needs no non-const copy, so lambdas that captured
// one need no `mutable`.
static void test_write_through_const_state() {
    const State<int> n = mutableStateOf(1);
    int runs = 0;
    Composer comp([&](ComposeScope& s) {
        ++runs;
        Text(s, std::to_string(n));
    });
    comp.update();
    auto write = [n] { n = n + 1; };
    write();
    CHECK(n.value() == 2);
    CHECK(comp.update() && runs == 2);   // and it notifies as usual
    n.set(5);
    CHECK(n.value() == 5);
    const State<int> other = mutableStateOf(9);
    n = other;             // through const: the value, the handle stays
    CHECK(n.value() == 9);
    n = 3;
    CHECK(other.value() == 9);
    const State<std::string> text = mutableStateOf(std::string());
    text = "abc";
    CHECK(text.value() == "abc");
}

int main() {
    std::printf("Miune core tests\n\n");
    test_state_basics();
    test_state_handle_syntax();
    test_write_through_const_state();
    test_state_not_read_outside_composition();
    test_targeted_recomposition();
    test_store_persistence();
    test_conditional_composition();
    test_column_layout();
    test_row_weight();
    test_button_size();
    test_input_click_and_hover();
    test_reuse_preserves_interaction();
    test_clickable_region_stack();
    test_draw_order();
    test_spacer_and_modifier_size();
    test_unread_state_unsubscribes();
    test_state_and_composer_lifetimes();
    test_image_content_id();

    std::printf("\n%d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}