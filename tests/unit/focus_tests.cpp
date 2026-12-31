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
#include "miune/testing/recording_canvas.hpp"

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
    State<int> clicks = State(0);
    State<std::string> text = State(std::string(""));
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
    State<std::string> text = State(std::string("hello"));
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
    State<int> clicks = State(0);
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
    State<std::string> text = State(std::string("abc"));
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

static void test_ring_shows_for_the_keyboard() {
    RecordingCanvas cv;
    State<int> clicks = State(0);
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
    CHECK(!ringAfter);    // a click leaves no ring
    comp.handleKeyDown(Key::Enter);
    CHECK(clicks == 2);
    cv.ops.clear();
    comp.draw(cv);
    ringAfter = std::any_of(cv.ops.begin(), cv.ops.end(), [](const std::string& op) {
        return op.rfind("strokeRound", 0) == 0 && op.find(" w2") != std::string::npos;
    });
    CHECK(ringAfter);     // a key on the button shows it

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
    std::printf("ok: the ring shows for the keyboard, not for a click\n");
}

// The rings of the last frame: strokes of width 2.
std::vector<Rect> rings(const test::Scene& scene) {
    std::vector<Rect> found;
    for (const test::DrawCall& call : scene.canvas.calls) {
        if (call.kind == test::DrawCall::Kind::StrokeRoundedRect && call.stroke.width == 2.f)
            found.push_back(call.rect.rounded());
    }
    return found;
}

void press(test::Scene& scene, Key key, Mods mods = {}) {
    scene.composer.handleKeyDown(key, mods);
    scene.frame();
}

void test_ring_on_every_clickable() {
    test::Scene scene(elementRoot([] {
        const auto stop = [](const char* key) { return Modifier{}.key(key).clickable([] {}); };
        return Column(Modifier{},
                      Box(stop("box").cornerRadius(8), Text("Card")),
                      Row(stop("row"), Text("Row")),
                      Column(stop("column"), Text("Column")),
                      Text("Link", {.color = Colors::primary}, stop("text")),
                      Button("Button", stop("button")),
                      Switch(true, [](bool) {}, stop("switch")));
    }));
    CHECK(rings(scene).empty());
    for (const char* key : {"box", "row", "column", "text", "button", "switch"}) {
        press(scene, Key::Tab);
        const Node* node = scene.node(key);
        CHECK(node && scene.composer.focusedNode() == node);
        const std::optional<FocusRing> ring = node ? node->focusRing() : std::nullopt;
        CHECK(ring && rings(scene) == std::vector<Rect>{ring->rect});
        CHECK(ring && ring->rect.merged(node->bounds) == ring->rect);   // nothing cut off
    }
    std::printf("ok: every clickable element shows the ring\n");
}

void test_ring_shows_on_its_own_color() {
    test::Scene scene(elementRoot([] { return Button("Go", [] {}); }));
    press(scene, Key::Tab);
    const Theme theme = Theme::Light();
    bool gap = false;
    for (const test::DrawCall& call : scene.canvas.calls) {
        gap = gap || (call.kind == test::DrawCall::Kind::StrokeRoundedRect &&
                      call.color == theme.surface);
    }
    CHECK(gap);
    std::printf("ok: a line inside the ring sets it off a button of the same color\n");
}

void test_held_key_clicks_once() {
    int clicks = 0;
    test::Scene scene(elementRoot([&clicks] { return Button("Go", [&clicks] { ++clicks; }); }));
    press(scene, Key::Tab);
    press(scene, Key::Space);
    scene.composer.handleKeyDown({.key = Key::Space, .repeat = true});
    scene.composer.handleKeyDown({.key = Key::Space, .repeat = true});
    CHECK(clicks == 1);
    std::printf("ok: a held key clicks once\n");
}

bool inView(const Node& node, const Node& view) {
    return node.bounds.y >= view.bounds.y && node.bounds.bottom() <= view.bounds.bottom() &&
           node.bounds.x >= view.bounds.x && node.bounds.right() <= view.bounds.right();
}

void test_tab_scrolls_to_the_focus() {
    test::Scene scene(elementRoot([] {
        return ScrollColumn(Modifier{}.key("view").width(200).height(100),
                            For(10, [](int item) {
                                return Button("Button " + std::to_string(item), [] {});
                            }));
    }));
    int seen = 0;
    for (int item = 0; item < 10; ++item) {
        press(scene, Key::Tab);
        const Node* focused = scene.composer.focusedNode();
        seen += focused && inView(*focused, *scene.node("view"));
        CHECK(rings(scene).size() == 1);
    }
    CHECK(seen == 10);
    press(scene, Key::Tab);   // around to the first
    CHECK(inView(*scene.composer.focusedNode(), *scene.node("view")));
    press(scene, Key::Tab, Mods::Shift);
    CHECK(inView(*scene.composer.focusedNode(), *scene.node("view")));
    std::printf("ok: Tab scrolls to what it focuses\n");
}

void test_tab_scrolls_nested_containers() {
    test::Scene scene(elementRoot([] {
        return ScrollColumn(
            Modifier{}.key("outer").width(200).height(100),
            Button("Top", [] {}),
            Spacer(Modifier{}.height(300)),
            ScrollRow(Modifier{}.key("inner").width(150),
                      For(6, [](int item) {
                          return Button("Button " + std::to_string(item), [] {});
                      })));
    }));
    press(scene, Key::Tab);
    for (int item = 0; item < 6; ++item) {
        press(scene, Key::Tab);
        const Node* focused = scene.composer.focusedNode();
        CHECK(focused && inView(*focused, *scene.node("inner")));
        CHECK(focused && inView(*focused, *scene.node("outer")));
    }
    std::printf("ok: Tab scrolls the containers around the focus too\n");
}

// A list of 100 between two buttons; every tenth item is a title.
struct ListScene {
    int picked = -1;
    int appKeys = 0;
    bool appTakesDown = false;
    test::Scene scene{elementRoot([this] {
        return Column(
            Modifier{}.width(200).onKey([this](const KeyEvent& e) {
                if (!appTakesDown || e.key != Key::Down) return false;
                ++appKeys;
                return true;
            }),
            Button("Before", [] {}),
            LazyColumn(100,
                       20,
                       Modifier{}.key("list").fillMaxWidth().height(100),
                       [this](int item) {
                           Modifier row = Modifier{}.fillMaxWidth().height(20);
                           if (item % 10 != 9) row.clickable([this, item] { picked = item; });
                           return Box(row, Text(std::to_string(item)));
                       }),
            Button("After", [] {}));
    })};

    // The item with the focus, and -1 when it cannot be seen.
    int focusedItem() {
        const Node* focused = scene.composer.focusedNode();
        if (!focused || !inView(*focused, *scene.node("list"))) return -1;
        press(scene, Key::Enter);
        return picked;
    }
    bool onButton(const char* label) {
        const Node* focused = scene.composer.focusedNode();
        return focused && focused->kind == NodeKind::Button &&
               static_cast<const ButtonNode*>(focused)->label == label;
    }
};

void test_list_is_one_tab_stop() {
    ListScene list;
    press(list.scene, Key::Tab);
    CHECK(list.onButton("Before"));
    press(list.scene, Key::Tab);
    CHECK(list.focusedItem() == 0);
    press(list.scene, Key::Down);
    press(list.scene, Key::Down);
    press(list.scene, Key::Tab);
    CHECK(list.onButton("After"));
    press(list.scene, Key::Tab, Mods::Shift);
    CHECK(list.focusedItem() == 2);   // back to where it was
    press(list.scene, Key::Tab, Mods::Shift);
    CHECK(list.onButton("Before"));
    std::printf("ok: a list is one Tab stop\n");
}

void test_arrows_go_through_a_list() {
    ListScene list;
    press(list.scene, Key::Tab);
    press(list.scene, Key::Tab);
    for (int item = 1; item <= 8; ++item) {
        press(list.scene, Key::Down);
        CHECK(list.focusedItem() == item);
    }
    press(list.scene, Key::PageDown);
    CHECK(list.focusedItem() == 13);
    press(list.scene, Key::PageUp);
    CHECK(list.focusedItem() == 8);
    press(list.scene, Key::Home);
    CHECK(list.focusedItem() == 0);
    press(list.scene, Key::Up);
    CHECK(list.focusedItem() == 0);
    press(list.scene, Key::End);
    CHECK(list.focusedItem() == 98);   // 99 is a title
    for (int item = 97; item >= 90; --item) {
        press(list.scene, Key::Up);
        CHECK(list.focusedItem() == item);
    }
    CHECK(rings(list.scene).size() == 1);
    // Two presses between frames count as two.
    list.scene.composer.handleKeyDown(Key::Home);
    list.scene.composer.handleKeyDown(Key::Down);
    list.scene.frame();
    CHECK(list.focusedItem() == 1);
    CHECK(list.scene.errors.empty());
    std::printf("ok: the arrow, page, Home and End keys go through a list\n");
}

void test_list_skips_items_without_focus() {
    ListScene list;
    press(list.scene, Key::Tab);
    press(list.scene, Key::Tab);
    for (int step = 0; step < 9; ++step) press(list.scene, Key::Down);
    CHECK(list.focusedItem() == 10);   // over the title, 9
    press(list.scene, Key::Up);
    CHECK(list.focusedItem() == 8);
    std::printf("ok: the arrows skip items that take no focus\n");
}

void test_app_keys_come_before_the_list() {
    ListScene list;
    list.appTakesDown = true;
    press(list.scene, Key::Tab);
    press(list.scene, Key::Tab);
    press(list.scene, Key::Down);
    CHECK(list.appKeys == 1);
    CHECK(list.focusedItem() == 0);
    std::printf("ok: the app's own key handlers come before the list\n");
}

} // namespace

int main() {
    test_tab_cycles_in_order();
    test_tab_places_caret_at_end();
    test_enter_space_activate_focused_button();
    test_enter_does_not_edit_single_line_text();
    test_ring_shows_for_the_keyboard();
    test_ring_on_every_clickable();
    test_ring_shows_on_its_own_color();
    test_held_key_clicks_once();
    test_tab_scrolls_to_the_focus();
    test_tab_scrolls_nested_containers();
    test_list_is_one_tab_stop();
    test_arrows_go_through_a_list();
    test_list_skips_items_without_focus();
    test_app_keys_come_before_the_list();
    std::printf("Focus tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
