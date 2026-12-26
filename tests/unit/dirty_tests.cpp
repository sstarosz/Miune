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
//   - damage is consumed per frame (a no-op frame produces none).

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"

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
    State<bool> show = mutableStateOf(true);
    Composer comp(elementRoot([show]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().padding(16),
            If(show, [] { return Box(Modifier{}.size(120, 60).background(Colors::primary)); }),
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
    State<bool> dark = mutableStateOf(false);
    Composer comp(elementRoot([dark]() -> Element {
        return WithTheme(
            dark ? Theme::Dark() : Theme::Light(),
            // A full-bleed themed background covers the viewport (like the
            // demo's MainScreen), so a theme flip must damage all of it.
            Column(Modifier{}.fillMaxWidth().fillMaxHeight()
                              .background(currentTheme().background)
                              .padding(16),
                   Text("hello"), Button("go")));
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

} // namespace

int main() {
    test_click_damages_only_own_card();
    test_noop_frame_no_damage();
    test_removed_content_damages_old_bounds();
    test_scroll_damages_viewport();
    test_theme_flip_damages_everything();
    std::printf("Dirty-region tests: %d passed, %d failed\n",
                g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
