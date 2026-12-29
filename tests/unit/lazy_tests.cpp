// Miune — headless tests for LAZY lists (LazyColumn).
//
// A LazyColumn(itemCount, itemHeight) with a 60px viewport and 24px items
// composes only ~5 items (viewport + buffer), regardless of itemCount; as
// the list scrolls, items that stay visible KEEP their node (recycling via
// keys), and the scroll clamps at the ends.

#include <cstdio>
#include <map>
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

// ---------------------------------------------------------------------------
// Tree walking helpers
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

Node* findLazy(Node& root) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == NodeKind::LazyColumn) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

// The keys of the item nodes currently composed (in draw order).
std::vector<std::string> composedKeys(Node& root) {
    std::vector<std::string> keys;
    walkTree(root, [&](Node& n) {
        if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) keys.push_back(n.key);
        return false;
    });
    return keys;
}

std::map<std::string, Node*> keyedNodes(Node& root) {
    std::map<std::string, Node*> out;
    walkTree(root, [&](Node& n) {
        if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) out[n.key] = &n;
        return false;
    });
    return out;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// Only the visible window (plus buffer) is composed: 5 items for a 60px
// viewport with 24px items — not all 100.
static void test_lazy_composes_only_window() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 100, 24,
                       [](int) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("item"));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();   // converge: the first pass guessed the viewport
    Node* lc = findLazy(*comp.rootNode());
    CHECK(lc != nullptr);
    if (!lc) return;
    const int composed = static_cast<int>(composedKeys(*comp.rootNode()).size());
    CHECK(composed == 5);        // 60/24 + 1 + buffer(2)
    CHECK(composed < 10);        // and certainly not 100
    const auto keys = composedKeys(*comp.rootNode());
    CHECK(keys[0] == "lazy-0");
    std::printf("ok: LazyColumn composes only the visible window\n");
}

// A 1000-item list still composes only ~5 nodes — the tree stays bounded.
static void test_lazy_bounded_for_huge_lists() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 1000, 24,
                       [](int) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("item"));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    CHECK(composedKeys(*comp.rootNode()).size() == 5);
    std::printf("ok: LazyColumn tree stays bounded for huge lists\n");
}

// Items keep their CHILDREN: each item is materialized as a full container
// (Box with its Text), not reduced to a bare node. A bare item node would be
// hit-testable but would DRAW NOTHING — the demo bug where the list looked
// empty while items could still be clicked.
static void test_lazy_items_keep_children() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 100, 24,
                       [](int i) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("Item " + std::to_string(i + 1)));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    const auto nodes = keyedNodes(*comp.rootNode());
    CHECK(nodes.count("lazy-0") == 1);
    Node* item = nodes.at("lazy-0");
    CHECK(item != nullptr);
    if (!item) return;
    CHECK(item->contentGroup != nullptr);   // children were materialized
    int textChildren = 0;
    std::string firstText;
    if (item->contentGroup) {
        for (auto& e : item->contentGroup->children) {
            if (e.kind == SlotEntry::Kind::Node && e.node &&
                e.node->kind == NodeKind::Text) {
                ++textChildren;
                if (firstText.empty())
                    firstText = static_cast<TextNode*>(e.node.get())->text;
            }
        }
    }
    CHECK(textChildren == 1);
    CHECK(firstText == "Item 1");
    std::printf("ok: LazyColumn items keep their content (children)\n");
}

// Scrolling recycles: items that stay visible keep their node pointer; new
// items appear and leaving items disappear.
static void test_lazy_recycles_nodes_on_scroll() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 100, 24,
                       [](int) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("item"));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    auto before = keyedNodes(*comp.rootNode());
    CHECK(before.count("lazy-0") == 1 && before.count("lazy-4") == 1);

    // Scroll down by one item (48px / 24px = item 2 at the top).
    Node* lc = findLazy(*comp.rootNode());
    if (!lc) return;
    comp.handleMouseWheel(lc->bounds.x + 10, lc->bounds.y + 10, -1);
    comp.update();
    comp.update();
    auto after = keyedNodes(*comp.rootNode());
    // lazy-2..lazy-4 were visible before and still are — recycled pointers.
    CHECK(after.count("lazy-2") == 1);
    CHECK(after["lazy-2"] == before["lazy-2"]);
    CHECK(after.count("lazy-3") == 1 && after["lazy-3"] == before["lazy-3"]);
    // lazy-5 entered, lazy-0 left.
    CHECK(after.count("lazy-5") == 1);
    CHECK(after.count("lazy-0") == 0);
    std::printf("ok: LazyColumn recycles item nodes as the window shifts\n");
}

// Scrolling clamps at the ends: the last items are visible at the bottom.
static void test_lazy_clamps_at_end() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 20, 24,
                       [](int) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("item"));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    Node* lc = findLazy(*comp.rootNode());
    if (!lc) return;
    comp.handleMouseWheel(lc->bounds.x + 10, lc->bounds.y + 10, -100);
    comp.update();
    comp.update();
    const auto keys = composedKeys(*comp.rootNode());
    CHECK(!keys.empty());
    CHECK(keys.back() == "lazy-19");   // the very last item is composed
    CHECK(keys[0] == "lazy-17");       // scroll clamps: 420/24 = 17
    std::printf("ok: LazyColumn clamps at the end of the list\n");
}

// Dragging the vertical scrollbar scrolls the list: the scroll State is
// written, the window shifts, and the composed keys change.
static void test_lazy_scrollbar_drag() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(16),
            LazyColumn(Modifier{}.fillMaxWidth().height(60), 100, 24,
                       [](int) -> Element {
                           return Box(Modifier{}.fillMaxWidth().height(24),
                                      Text("item"));
                       }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    Node* lc = findLazy(*comp.rootNode());
    if (!lc) return;
    auto* s = static_cast<LazyColumnNode*>(lc);
    CHECK(s->scroll.value() == 0);
    const int barX = s->bounds.right() - 6;
    const int y0 = s->bounds.y;
    // Press on the bar track (thumb at the top), drag it to the bottom: the
    // scroll jumps near the end and the window shifts to the last items.
    comp.handleMouseDown(barX, y0 + 5);
    comp.handleMouseMove(barX, y0 + 50);
    CHECK(s->scroll.value() > 1500);          // ~1885 of 2340 max
    comp.update();
    comp.update();
    const auto keys = composedKeys(*comp.rootNode());
    CHECK(!keys.empty());
    // Full scroll: the window shows the LAST items (97..99 for 100 @ 24px).
    CHECK(keys[0].rfind("lazy-9", 0) == 0);
    comp.handleMouseUp(barX, y0 + 50);
    std::printf("ok: lazy scrollbar drag scrolls the list window\n");
}

// The scrollbar colors come from the ACTIVE theme at build time — in dark
// mode the track/thumb must be the DARK theme's (dark) colors, not the
// light-gray static defaults (regression: "scroll bar style is broken in
// dark mode"). Like the demo, the list lives in a DEFERRED section so it is
// built while the theme is active.
static Element DarkListSection() {
    return Column(
        Modifier{}.padding(16),
        LazyColumn(Modifier{}.fillMaxWidth().height(60), 100, 24,
                   [](int) -> Element {
                       return Box(Modifier{}.fillMaxWidth().height(24),
                                  Text("x"));
                   }));
}

static void test_lazy_scrollbar_colors_follow_theme() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return WithTheme(Theme::Dark(), DarkListSection);
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    Node* lc = findLazy(*comp.rootNode());
    CHECK(lc != nullptr);
    if (!lc) return;
    auto* s = static_cast<LazyColumnNode*>(lc);
    // Dark theme border = 0xFF3A3A40 (r=58); the light static default
    // Colors::border = 0xFFD9D9DE (r=217). The ctor must have picked the
    // dark theme's color up (alpha'd), so the RGB must be dark.
    CHECK(s->trackColor.r < 120);
    CHECK(s->thumbColor.r < 160);
    std::printf("ok: scrollbar colors follow the active theme (dark)\n");
}

// Regression: dragging the LazyColumn scrollbar with a track shorter than
// the 24px minimum thumb used to build an INVERTED std::clamp range in
// scrollbarDrag and assert.
static void test_lazy_scroll_drag_short_track() {
    HeadlessCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return LazyColumn(Modifier{}.fillMaxWidth().height(10), 100, 24,
                          [](int) -> Element {
                              return Box(Modifier{}.fillMaxWidth().height(24),
                                         Text("x"));
                          });
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    comp.update();
    Node* lc = findLazy(*comp.rootNode());
    CHECK(lc != nullptr);
    if (!lc) return;
    auto* s = static_cast<LazyColumnNode*>(lc);
    const int barX = s->bounds.right() - 6;
    comp.handleMouseDown(barX, s->bounds.y + 5);   // press the 10px-tall bar
    comp.handleMouseMove(barX, s->bounds.y + 8);   // used to assert
    comp.handleMouseUp(barX, s->bounds.y + 8);
    CHECK(s->scroll.value() >= 0);
    std::printf("ok: LazyColumn drag on a track shorter than the thumb\n");
}

// Every frame shows all rows that fit: the first one, the one after a part
// around the list changed, and the one after the window grew.
static void test_lazy_no_half_empty_frame() {
    constexpr int kItemHeight = 20;
    const State<int> value(0);
    test::Scene scene(elementRoot([value] {
                          return Column(Modifier{}.fillMaxHeight(),
                                        Text("Value " + std::to_string(value.value())),
                                        Box(Modifier{}.weight(1),
                                            LazyColumn(Modifier{}, 1000, kItemHeight, [](int i) {
                                                return Text("Item " + std::to_string(i));
                                            })));
                      }),
                      400, 600);
    const auto full = [&] {
        const Node& list = *scene.nodes(NodeKind::LazyColumn).front();
        const int rows = (list.bounds.h + kItemHeight - 1) / kItemHeight;
        return rows > 0 && scene.canvas.findText("Item " + std::to_string(rows - 1)) != nullptr;
    };
    CHECK(full());
    CHECK(!scene.frame());
    value.set(1);
    CHECK(scene.frame());
    CHECK(full());
    CHECK(!scene.frame());
    scene.composer.setViewport(400, 1200);
    CHECK(scene.frame());
    CHECK(full());
    CHECK(!scene.frame());
    std::printf("ok: LazyColumn never draws a half-empty frame\n");
}

// An item may be nothing, or a section function: each keeps its own place in the
// list, and the list comes to rest.
void test_lazy_items_of_any_kind() {
    test::Scene scene(elementRoot([]() -> Element {
        return LazyColumn(Modifier{}.fillMaxWidth().height(100), 50, 20, [](int i) -> Element {
            switch (i % 3) {
                case 0: return Element::none();
                case 1: return Text("text " + std::to_string(i));
                default:
                    return Element(std::function<Element()>([i]() -> Element {
                        return Text("section " + std::to_string(i));
                    }));
            }
        });
    }));
    for (int i = 0; i < 3; ++i) {
        scene.frame();
    }
    CHECK(!scene.frame()); // nothing left to redraw
    const auto isAt = [&](std::string_view text, float y) {
        const test::DrawCall* call = scene.canvas.findText(text);
        return call && call->rect.y == y;
    };
    CHECK(isAt("text 1", 20.f));
    CHECK(isAt("section 2", 40.f));
    CHECK(isAt("text 4", 80.f));

    scene.composer.handleMouseWheel(50, 50, -1.f); // 48 down
    for (int i = 0; i < 3; ++i) {
        scene.frame();
    }
    CHECK(!scene.frame());
    CHECK(isAt("text 4", 32.f));
    CHECK(isAt("section 5", 52.f));
    std::printf("ok: LazyColumn items may be nothing or a section\n");
}

} // namespace

int main() {
    test_lazy_composes_only_window();
    test_lazy_bounded_for_huge_lists();
    test_lazy_items_keep_children();
    test_lazy_recycles_nodes_on_scroll();
    test_lazy_clamps_at_end();
    test_lazy_scrollbar_drag();
    test_lazy_scrollbar_colors_follow_theme();
    test_lazy_scroll_drag_short_track();
    test_lazy_no_half_empty_frame();
    test_lazy_items_of_any_kind();
    std::printf("Lazy tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
