// Miune — headless tests for Tab focus traversal and keyboard activation.
//
//   - Tab / Shift+Tab cycle focus through focusable nodes (text widgets and
//     clickables) in draw order, wrapping around; the caret lands at the end
//     of a focused text widget.
//   - Enter / Space activate the focused clickable (buttons, switches).
//   - Clicking a clickable focuses it (focus ring), clicking elsewhere
//     defocuses.

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"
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

// Recording canvas with an op log, to assert the focus ring is painted.
struct RecordingCanvas : Canvas {
    std::vector<std::string> ops;
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect& r, Color) override {
        ops.push_back("fillRect " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h));
    }
    void fillRoundedRect(const Rect& r, float rad, Color) override {
        ops.push_back("fillRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad));
    }
    void strokeRoundedRect(const Rect& r, float rad, float w, Color) override {
        ops.push_back("strokeRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad) +
                      " w" + std::to_string((int)w));
    }
    void drawText(std::string_view text, const Font&, Color, int, int) override {
        ops.push_back("text[" + std::string(text) + "]");
    }
};

// ---------------------------------------------------------------------------
// Tree walking helpers (same as dsl_tests.cpp)
// ---------------------------------------------------------------------------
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

// Focusables in draw order (mirrors the Composer's traversal).
std::vector<Node*> focusables(Node& root) {
    std::vector<Node*> out;
    walkTree(root, [&](Node& n) {
        if (n.isFocusable() || n.mod.clickable_) out.push_back(&n);
        return false;
    });
    return out;
}

Node* findKind(Node& root, NodeKind kind) {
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

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_tab_cycles_in_order() {
    HeadlessCanvas cv;
    State<int> clicks = mutableStateOf(0);
    State<std::string> text = mutableStateOf(std::string(""));
    Composer comp(elementRoot([clicks, text]() -> Element {
        return Column(
            Modifier{}.padding(16),
            Button("A", Modifier{}.clickable([clicks]() mutable { clicks = clicks + 1; })),
            TextField(text),
            Button("B", Modifier{}.clickable([clicks]() mutable { clicks = clicks + 1; })));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    auto order = focusables(*comp.rootNode());
    CHECK(order.size() == 3);
    if (order.size() != 3) return;
    CHECK(order[0]->kind == NodeKind::Button);
    CHECK(order[1]->kind == NodeKind::TextField);
    CHECK(order[2]->kind == NodeKind::Button);

    comp.handleKeyDown(Key::Tab);
    CHECK(comp.focusedNode() == order[0]);
    CHECK(order[0]->focused);
    comp.handleKeyDown(Key::Tab);
    CHECK(comp.focusedNode() == order[1]);
    CHECK(!order[0]->focused && order[1]->focused);
    comp.handleKeyDown(Key::Tab);
    CHECK(comp.focusedNode() == order[2]);
    comp.handleKeyDown(Key::Tab);                 // wraps to the first
    CHECK(comp.focusedNode() == order[0]);
    comp.handleKeyDown(Key::Tab, Mods::Shift);  // reverse
    CHECK(comp.focusedNode() == order[2]);
    std::printf("ok: Tab cycles focus in draw order and wraps\n");
}

static void test_tab_places_caret_at_end() {
    HeadlessCanvas cv;
    State<std::string> text = mutableStateOf(std::string("hello"));
    Composer comp(elementRoot([text]() -> Element {
        return Column(Modifier{}.padding(16), TextField(text));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    comp.handleKeyDown(Key::Tab);
    Node* f = findKind(*comp.rootNode(), NodeKind::TextField);
    CHECK(comp.focusedNode() == f);
    if (f) CHECK(static_cast<TextFieldNode*>(f)->caret == 5);
    // Typing after Tab inserts at the end.
    comp.handleText("!");
    CHECK(text.value() == "hello!");
    std::printf("ok: Tab focuses a text field with the caret at the end\n");
}

static void test_enter_space_activate_focused_button() {
    HeadlessCanvas cv;
    State<int> clicks = mutableStateOf(0);
    Composer comp(elementRoot([clicks]() -> Element {
        return Column(Modifier{}.padding(16),
                      Button("Go", Modifier{}.clickable(
                          [clicks]() mutable { clicks = clicks + 1; })));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    comp.handleKeyDown(Key::Tab);           // focus the button
    CHECK(clicks == 0);
    comp.handleKeyDown(Key::Enter);         // activate
    CHECK(clicks == 1);
    comp.handleKeyDown(Key::Space);         // activate (keyboard standard)
    CHECK(clicks == 2);
    comp.handleKeyDown(Key::Escape);        // defocus
    CHECK(comp.focusedNode() == nullptr);
    comp.handleKeyDown(Key::Enter);         // nothing focused → no-op
    CHECK(clicks == 2);
    std::printf("ok: Enter/Space activate the focused clickable\n");
}

static void test_enter_does_not_edit_single_line_text() {
    HeadlessCanvas cv;
    State<std::string> text = mutableStateOf(std::string("abc"));
    Composer comp(elementRoot([text]() -> Element {
        return Column(Modifier{}.padding(16), TextField(text));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    comp.handleKeyDown(Key::Tab);
    CHECK(comp.focusedNode() != nullptr);
    comp.handleKeyDown(Key::Enter);
    CHECK(text.value() == "abc");   // no newline in a single-line field
    std::printf("ok: Enter does not alter single-line text\n");
}

static void test_click_focuses_button_and_paints_ring() {
    RecordingCanvas cv;
    State<int> clicks = mutableStateOf(0);
    Composer comp(elementRoot([clicks]() -> Element {
        return Column(Modifier{}.padding(16),
                      Button("Go", Modifier{}.clickable(
                          [clicks]() mutable { clicks = clicks + 1; })));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 300);
    comp.update();
    Node* b = findKind(*comp.rootNode(), NodeKind::Button);
    CHECK(b != nullptr);
    if (!b) return;

    comp.draw(cv);
    bool ringBefore =
        std::any_of(cv.ops.begin(), cv.ops.end(), [](const std::string& op) {
            return op.rfind("strokeRound", 0) == 0 && op.find(" w2") != std::string::npos;
        });
    CHECK(!ringBefore);   // no focus ring before focusing

    comp.handleMouseDown(b->bounds.x + b->bounds.w / 2,
                         b->bounds.y + b->bounds.h / 2);
    comp.handleMouseUp(b->bounds.x + b->bounds.w / 2,
                       b->bounds.y + b->bounds.h / 2);
    CHECK(comp.focusedNode() == b);
    CHECK(clicks == 1);
    cv.ops.clear();
    comp.draw(cv);
    bool ringAfter =
        std::any_of(cv.ops.begin(), cv.ops.end(), [](const std::string& op) {
            return op.rfind("strokeRound", 0) == 0 && op.find(" w2") != std::string::npos;
        });
    CHECK(ringAfter);     // focus ring painted

    // Clicking elsewhere drops the focus ring.
    comp.handleMouseDown(300, 250);
    CHECK(comp.focusedNode() == nullptr);
    cv.ops.clear();
    comp.draw(cv);
    ringAfter = std::any_of(cv.ops.begin(), cv.ops.end(),
                            [](const std::string& op) {
                                return op.rfind("strokeRound", 0) == 0 &&
                                       op.find(" w2") != std::string::npos;
                            });
    CHECK(!ringAfter);
    std::printf("ok: click focuses a button and the ring tracks focus\n");
}

} // namespace

int main() {
    test_tab_cycles_in_order();
    test_tab_places_caret_at_end();
    test_enter_space_activate_focused_button();
    test_enter_does_not_edit_single_line_text();
    test_click_focuses_button_and_paints_ring();
    std::printf("Focus tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
