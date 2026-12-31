// Miune — headless tests for scroll containers (ScrollColumn).
//
// Raster metrics: 7 px/char, 14 px line height. A ScrollColumn with
// height(60) and six 14px children has 84px of content in a 60px viewport.
//
//   - the viewport is bounded by the constraint/modifier, the content
//     overflows, and the wheel scrolls with clamping
//   - children are placed at scrolled (on-screen) positions
//   - off-viewport content is clipped to the viewport (pixel check)
//   - a scrollbar is drawn when the content overflows
//   - no overflow -> no scrolling, no scrollbar

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/side_panel.hpp"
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

// Deterministic metrics + op log (no pixel clipping).
struct RecordingCanvas : Canvas {
    std::vector<std::string> ops;
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect& r) override {
        ops.push_back("clip " + std::to_string(r.x) + "," + std::to_string(r.y) +
                      " " + std::to_string(r.w) + "x" + std::to_string(r.h));
    }
    void popClip() override { ops.push_back("unclip"); }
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
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view text, const Font&, Color, int, int) override {
        ops.push_back("text[" + std::string(text) + "]");
    }
};

// Pixel canvas with clipping (setPixel honors the clip stack).
struct RasterCanvas : Canvas {
    std::vector<uint32_t> pixels;
    std::vector<Rect> clips_;
    int width = 0;
    int height = 0;
    using Canvas::resize;
    void resize(int w, int h) {
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    }
    void beginFrame() override { std::fill(pixels.begin(), pixels.end(), 0u); }
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect& r) override { clips_.push_back(r); }
    void popClip() override {
        if (!clips_.empty()) clips_.pop_back();
    }
    void fillRect(const Rect& r, Color c) override {
        for (int y = r.y; y < r.bottom(); ++y)
            for (int x = r.x; x < r.right(); ++x) setPixel(x, y, c);
    }
    void fillRoundedRect(const Rect& r, float /*rad*/, Color c) override {
        fillRect(r, c);
    }
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view text, const Font&, Color c, int x, int y) override {
        int cx = x;
        for (char ch : text) {
            if (ch == 'x' || ch == 'a') {   // draw a small block so pixels exist
                for (int yy = y + 2; yy < y + 12; ++yy)
                    for (int xx = cx; xx < cx + 5; ++xx) setPixel(xx, yy, c);
            }
            cx += 7;
        }
    }
    uint32_t pixelAt(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return 0;
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + x];
    }
    bool clipped(int x, int y) const {
        for (const Rect& r : clips_) {
            if (!r.contains(x, y)) return false;
        }
        return true;
    }
    void setPixel(int x, int y, Color c) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        if (!clipped(x, y)) return;
        pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + x] = c.toARGB();
    }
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

Node* findScroll(Node& root) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == NodeKind::ScrollColumn) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

static Element SixTexts() {
    return Column(
        Modifier{}.fillMaxWidth().padding(16),
        ScrollColumn(Modifier{}.fillMaxWidth().height(60),
                     Text("x"), Text("x"), Text("x"),
                     Text("x"), Text("x"), Text("x")));
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// A weighted list takes the space that is left, not the size of its content.
static void test_weighted_lists_get_the_space_left() {
    const auto listBounds = [](Composer::RootFn root) {
        RecordingCanvas cv;
        Composer comp(std::move(root));
        comp.setMeasureCanvas(&cv);
        comp.setViewport(400, 200);
        comp.update();
        auto* column = static_cast<ColumnNode*>(comp.rootNode());
        return column->flatChildren_[1]->bounds;
    };
    const Rect scroll = listBounds(elementRoot([]() -> Element {
        return Column(Modifier{}.fillMaxHeight(), Text("header"),
                      ScrollColumn(Modifier{}.weight(1), For(30, [](int) { return Text("x"); })));
    }));
    CHECK(scroll.y == 14 && scroll.h == 186);
    const Rect lazy = listBounds(elementRoot([]() -> Element {
        return Column(Modifier{}.fillMaxHeight(), Text("header"),
                      LazyColumn(100, 24, Modifier{}.weight(1),
                                 [](int) -> Element { return Text("x"); }));
    }));
    CHECK(lazy.y == 14 && lazy.h == 186);
    // A Column with its own height shares out that, not the window's.
    const Rect sized = listBounds(elementRoot([]() -> Element {
        return Column(Modifier{}.height(100), Text("header"),
                      ScrollColumn(Modifier{}.weight(1), For(30, [](int) { return Text("x"); })));
    }));
    CHECK(sized.h == 86);
    std::printf("ok: a weighted list gets the space that is left\n");
}

static void test_scroll_viewport_and_clamp() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixTexts(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    CHECK(sc != nullptr);
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    CHECK(s->measuredSize.h == 60);       // viewport bounded by the modifier
    CHECK(s->contentH_ == 6 * 14);        // 84px of content
    CHECK(s->scrollY == 0);
    // Wheel inside the viewport scrolls, clamped to 84-60 = 24.
    comp.handleMouseWheel(100, 50, -1);   // wheel down: toward the bottom
CHECK(s->scrollY == 24);
    comp.handleMouseWheel(100, 50, -1);   // wheel down: toward the bottom
CHECK(s->scrollY == 24);              // already at the bottom
    comp.handleMouseWheel(100, 50, 1);    // wheel up: toward the top
CHECK(s->scrollY == 0);
    // Wheel outside the viewport is a no-op.
    comp.handleMouseWheel(100, 5, 1);
    CHECK(s->scrollY == 0);
    std::printf("ok: ScrollColumn viewport + wheel clamp\n");
}

static void test_scroll_places_children_scrolled() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixTexts(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    comp.handleMouseWheel(100, 50, -1);   // wheel down: toward the bottom
// scrollY 24
    comp.update();                        // re-layout re-places children
    // Children are placed at on-screen (scrolled) positions: the viewport
    // top is s->bounds.y + 0; the first child starts above it (scrolled out).
    const int top = s->bounds.y;
    const int firstY = s->flatChildren_[0]->bounds.y;
    CHECK(firstY == top - 24);
    CHECK(s->flatChildren_[2]->bounds.y == top - 24 + 2 * 14);
    std::printf("ok: ScrollColumn places children at scrolled positions\n");
}

static void test_scroll_clips_to_viewport() {
    RasterCanvas cv;
    cv.resize(400, 120);
    Composer comp(elementRoot([]() -> Element { return SixTexts(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    auto render = [&]() {
        cv.beginFrame();
        comp.draw(cv);
        cv.endFrame();
    };
    // Render: the first text is visible inside the viewport; the last text
    // (at content y = 5*14 = 70..84, viewport bottom 60) is clipped away.
    render();
    const int viewBottom = s->bounds.y + s->bounds.h;
    const int textX = s->bounds.x + 2;
    CHECK(cv.pixelAt(textX, s->bounds.y + 5) != 0u);       // first text drawn
    CHECK(cv.pixelAt(textX, viewBottom + 15) == 0u);       // last text clipped
    // Scroll to the end: the first text scrolls out above, the last is now
    // visible.
    comp.handleMouseWheel(100, 50, -1);   // wheel down: toward the bottom
    comp.update();
    render();
    CHECK(cv.pixelAt(textX, s->bounds.y + 5) == 0u);       // first text gone
    CHECK(cv.pixelAt(textX, viewBottom - 5) != 0u);        // last text visible
    std::printf("ok: ScrollColumn clips content to the viewport\n");
}

static void test_scroll_scrollbar_when_overflow() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixTexts(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    comp.draw(cv);
    // The scrollbar track + thumb are fillRound ops at the right edge.
    const int barX = s->bounds.right() - 6;
    int bars = 0;
    for (const auto& op : cv.ops) {
        if (op.rfind("fillRound " + std::to_string(barX), 0) == 0) ++bars;
    }
    CHECK(bars >= 2);   // track + thumb
    std::printf("ok: ScrollColumn draws a scrollbar when overflowing\n");
}

// The first node of a kind, and where its first child is.
static std::pair<Rect, Rect> viewAndChild(Composer& comp, NodeKind kind) {
    std::pair<Rect, Rect> found;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind != kind) return false;
        found.first = n.bounds;
        bool first = true;
        forEachNodeInGroup(*n.contentGroup, [&](Node& child) {
            if (first) found.second = child.bounds;
            first = false;
        });
        return true;
    });
    return found;
}

// The content keeps clear of the scrollbar, and has all of the room without one.
static void test_scroll_room_for_the_scrollbar() {
    const auto shown = [](NodeKind kind, int items) {
        RecordingCanvas cv;
        Composer comp(elementRoot([=]() -> Element {
            if (kind == NodeKind::LazyColumn) {
                return LazyColumn(items, 20, Modifier{}.fillMaxWidth().height(100), [](int) {
                    return Box(Modifier{}.fillMaxWidth().height(20));
                });
            }
            if (kind == NodeKind::ScrollRow) {
                return ScrollRow(Modifier{}.width(100).height(60), For(items, [](int) {
                    return Box(Modifier{}.width(20).fillMaxHeight());
                }));
            }
            return ScrollColumn(Modifier{}.fillMaxWidth().height(100), For(items, [](int) {
                return Box(Modifier{}.fillMaxWidth().height(20));
            }));
        }));
        comp.setMeasureCanvas(&cv);
        comp.setViewport(300, 200);
        comp.update();
        return viewAndChild(comp, kind);
    };
    for (const NodeKind kind : {NodeKind::ScrollColumn, NodeKind::LazyColumn}) {
        const auto [view, child] = shown(kind, 5);
        CHECK(view.w == 300 && child.w == 300);
        const auto [scrolled, beside] = shown(kind, 6);
        CHECK(scrolled.w == 300 && beside.w == 300 - detail::kScrollbarRoom);
    }
    CHECK(shown(NodeKind::ScrollRow, 5).second.h == 60);
    CHECK(shown(NodeKind::ScrollRow, 6).second.h == 60 - detail::kScrollbarRoom);

    // As wide as its content: the scrollbar comes on top of that.
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Row(Modifier{}, ScrollColumn(Modifier{}.height(50), For(6, [](int) {
            return Box(Modifier{}.size(80, 20));
        })));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 200);
    comp.update();
    const auto [view, child] = viewAndChild(comp, NodeKind::ScrollColumn);
    CHECK(view.w == 80 + detail::kScrollbarRoom && child.w == 80);
    std::printf("ok: the content keeps clear of the scrollbar\n");
}

static void test_scroll_no_overflow_no_scroll() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().padding(16),
            ScrollColumn(Modifier{}.fillMaxWidth().height(100),
                         Text("x"), Text("x")));   // 28px content < 100px
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    comp.handleMouseWheel(100, 50, -1);   // wheel down: toward the bottom
    CHECK(s->scrollY == 0);
    comp.draw(cv);
    const int barX = s->bounds.right() - 6;
    bool bar = false;
    for (const auto& op : cv.ops) {
        if (op.rfind("fillRound " + std::to_string(barX), 0) == 0) bar = true;
    }
    CHECK(!bar);
    std::printf("ok: no overflow -> no scrolling, no scrollbar\n");
}

// ---------------------------------------------------------------------------
// ScrollRow (horizontal) tests. Six 30px boxes = 180px of content in an
// 80px viewport.
// ---------------------------------------------------------------------------

static Element SixBoxes() {
    return Column(
        Modifier{}.fillMaxWidth().padding(16),
        ScrollRow(Modifier{}.width(80).height(40),
                  Box(Modifier{}.width(30), Text("x")),
                  Box(Modifier{}.width(30), Text("x")),
                  Box(Modifier{}.width(30), Text("x")),
                  Box(Modifier{}.width(30), Text("x")),
                  Box(Modifier{}.width(30), Text("x")),
                  Box(Modifier{}.width(30), Text("x"))));
}

static void test_scrollrow_viewport_and_hwheel() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixBoxes(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    CHECK(sr != nullptr);
    if (!sr) return;
    auto* s = static_cast<ScrollRowNode*>(sr);
    CHECK(s->measuredSize.w == 80);       // viewport bounded by the modifier
    CHECK(s->contentW_ == 6 * 30);        // 180px of content
    CHECK(s->scrollX == 0);
    // Horizontal wheel scrolls, clamped to 180-80 = 100.
    comp.handleMouseWheel(50, 30, -1, /*horizontal=*/true);
    CHECK(s->scrollX == 48);
    comp.handleMouseWheel(50, 30, -1, true);
    CHECK(s->scrollX == 96);
    comp.handleMouseWheel(50, 30, -1, true);
    CHECK(s->scrollX == 100);             // clamped at the end
    comp.handleMouseWheel(50, 30, 1, true);
    CHECK(s->scrollX == 52);
    // A plain (vertical) wheel over a ScrollRow scrolls it horizontally too
    // (Compose-style: the wheel scrolls the hovered container in whatever
    // direction it has, so a regular mouse wheel can drive the strip).
    comp.handleMouseWheel(50, 30, -1, false);
    CHECK(s->scrollX == 100);             // 52 + 48, clamped at the end
    comp.handleMouseWheel(50, 30, 1, false);
    CHECK(s->scrollX == 52);              // and back toward the start
    std::printf("ok: ScrollRow viewport + horizontal wheel clamp\n");
}

static void test_scrollrow_places_children_scrolled() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixBoxes(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    if (!sr) return;
    auto* s = static_cast<ScrollRowNode*>(sr);
    comp.handleMouseWheel(50, 30, -1, true);   // scrollX 48
    comp.update();
    CHECK(s->flatChildren_[0]->bounds.x == s->bounds.x - 48);
    CHECK(s->flatChildren_[2]->bounds.x == s->bounds.x + 60 - 48);
    std::printf("ok: ScrollRow places children at scrolled positions\n");
}

static void test_scrollrow_clips() {
    RasterCanvas cv;
    cv.resize(400, 120);
    Composer comp(elementRoot([]() -> Element { return SixBoxes(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    if (!sr) return;
    auto* s = static_cast<ScrollRowNode*>(sr);
    auto render = [&]() {
        cv.beginFrame();
        comp.draw(cv);
        cv.endFrame();
    };
    render();
    // First box visible; the sixth (at content x = 150..180) is clipped away.
    const int boxY = s->bounds.y + 7;   // inside the 14px-tall boxes
    CHECK(cv.pixelAt(s->bounds.x + 3, boxY) != 0u);
    CHECK(cv.pixelAt(s->bounds.x + s->bounds.w + 15, boxY) == 0u);
    // Scroll to the end: the first box is gone, the last is visible (the
    // sixth box at content x = 150..180 lands at viewport x = 50..80).
    comp.handleMouseWheel(50, 30, -100, true);
    comp.update();
    render();
    CHECK(cv.pixelAt(s->bounds.x + 3, boxY) == 0u);
    CHECK(cv.pixelAt(s->bounds.x + 52, boxY) != 0u);   // inside the 6th box
    std::printf("ok: ScrollRow clips content to the viewport\n");
}

// Dragging the vertical scrollbar scrolls the ScrollColumn: press on the bar
// track, drag the pointer down, release — scrollY follows the thumb.
static void test_scrollbar_drag_vertical() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixTexts(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    CHECK(s->scrollY == 0);
    const int barX = s->bounds.right() - 6;   // the 4px bar's center column
    const int y0 = s->bounds.y;
    // Press on the bar track (over the thumb at the top), drag to the bottom.
    comp.handleMouseDown(barX, y0 + 5);
    comp.handleMouseMove(barX, y0 + 50);
    CHECK(s->scrollY == 24);   // dragged to the end (maxScroll = 84-60)
    comp.handleMouseUp(barX, y0 + 50);
    // A click on the track without a drag must not leave the drag active.
    comp.handleMouseDown(barX, y0 + 30);
    comp.handleMouseMove(barX, y0 + 32);
    comp.handleMouseUp(barX, y0 + 32);
    std::printf("ok: vertical scrollbar drag scrolls the ScrollColumn\n");
}

// Dragging the horizontal scrollbar scrolls the ScrollRow.
static void test_scrollbar_drag_horizontal() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element { return SixBoxes(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    if (!sr) return;
    auto* s = static_cast<ScrollRowNode*>(sr);
    CHECK(s->scrollX == 0);
    const int barY = s->bounds.bottom() - 6;   // the 4px bar's center row
    const int x0 = s->bounds.x;
    // Press on the bar (thumb at the left), drag to the right end.
    comp.handleMouseDown(x0 + 5, barY);
    comp.handleMouseMove(x0 + 60, barY);
    CHECK(s->scrollX == 100);   // dragged to the end (maxScroll = 180-80)
    comp.handleMouseUp(x0 + 60, barY);
    std::printf("ok: horizontal scrollbar drag scrolls the ScrollRow\n");
}

// Regression: dragging the vertical scrollbar of a ScrollColumn whose track
// is shorter than the 24px minimum thumb used to build an INVERTED
// std::clamp range in scrollbarDrag (y0 + trackH - thumbH < y0) and assert.
static void test_scroll_drag_short_track() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return ScrollColumn(Modifier{}.fillMaxWidth().height(10),
                            Text("x"), Text("x"), Text("x"),
                            Text("x"), Text("x"), Text("x"));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    CHECK(sc != nullptr);
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    CHECK(s->contentH_ == 6 * 14);        // overflows the 10px viewport
    const int barX = s->bounds.right() - 6;
    comp.handleMouseDown(barX, s->bounds.y + 5);   // press the 10px-tall bar
    comp.handleMouseMove(barX, s->bounds.y + 8);   // used to assert
    comp.handleMouseUp(barX, s->bounds.y + 8);
    CHECK(s->scrollY >= 0);
    std::printf("ok: ScrollColumn drag on a track shorter than the thumb\n");
}

// Regression: press the thumb in a normal viewport, then SHRINK the viewport
// while the button is held — the next drag event used to assert because the
// track became shorter than the 24px minimum thumb.
static void test_scroll_drag_survives_viewport_shrink() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight(),
                            Text("x"), Text("x"), Text("x"), Text("x"),
                            Text("x"), Text("x"), Text("x"), Text("x"),
                            Text("x"), Text("x"));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sc = findScroll(*comp.rootNode());
    if (!sc) return;
    auto* s = static_cast<ScrollColumnNode*>(sc);
    CHECK(s->contentH_ == 10 * 14);       // overflows the 120px viewport
    const int barX = s->bounds.right() - 6;
    comp.handleMouseDown(barX, s->bounds.y + 60);   // press in a 120px track
    // Shrink the viewport while the button is held.
    comp.setViewport(400, 20);
    comp.update();
    comp.handleMouseMove(barX, s->bounds.y + 30);   // used to assert
    comp.handleMouseUp(barX, s->bounds.y + 30);
    CHECK(s->scrollY >= 0);
    std::printf("ok: ScrollColumn drag survives a viewport shrink\n");
}

// Regression: same inverted-range assert in the ScrollRow's horizontal bar
// when the track is narrower than the 24px minimum thumb.
static void test_scrollrow_drag_short_track() {
    RecordingCanvas cv;
    Composer comp(elementRoot([]() -> Element {
        return ScrollRow(Modifier{}.width(10).height(40),
                         Box(Modifier{}.width(30), Text("x")),
                         Box(Modifier{}.width(30), Text("x")),
                         Box(Modifier{}.width(30), Text("x")),
                         Box(Modifier{}.width(30), Text("x")),
                         Box(Modifier{}.width(30), Text("x")),
                         Box(Modifier{}.width(30), Text("x")));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    CHECK(sr != nullptr);
    if (!sr) return;
    auto* s = static_cast<ScrollRowNode*>(sr);
    CHECK(s->contentW_ == 6 * 30);        // overflows the 10px viewport
    const int barY = s->bounds.bottom() - 6;
    comp.handleMouseDown(s->bounds.x + 5, barY);   // press the 10px-wide bar
    comp.handleMouseMove(s->bounds.x + 7, barY);   // used to assert
    comp.handleMouseUp(s->bounds.x + 7, barY);
    CHECK(s->scrollX >= 0);
    std::printf("ok: ScrollRow drag on a track narrower than the thumb\n");
}

// Presses the button in the middle of the scrollbar of the list `key`, and
// tells how far the list has scrolled.
int scrolledByPress(test::Scene& scene, std::string_view key) {
    const auto* list = static_cast<const ScrollColumnNode*>(scene.node(key));
    const int x = list->bounds.right() - 4;
    const int y = list->bounds.y + list->bounds.h / 2;
    scene.composer.handleMouseMove(x, y);
    scene.composer.handleMouseDown(x, y);
    scene.composer.handleMouseMove(x, y + 20);
    scene.composer.handleMouseUp(x, y + 20);
    scene.frame();
    return static_cast<const ScrollColumnNode*>(scene.node(key))->scrollY;
}

// A scrollbar takes a press only where it can be seen: not under an element
// that lies over it, and not where its list is scrolled out of an outer one.
void test_covered_scrollbar_takes_no_press() {
    const auto longList = [] {
        return ScrollColumn(Modifier{}.width(200).height(100).key("list"),
                            Spacer(Modifier{}.size(10, 500)));
    };
    {
        test::Scene scene(elementRoot([=]() -> Element { return longList(); }));
        CHECK(scrolledByPress(scene, "list") > 0); // nothing over it
    }
    State<int> clicks(0);
    const Modifier counts = Modifier{}.clickable([clicks] { clicks = clicks.value() + 1; });
    {
        test::Scene scene(elementRoot([=]() -> Element {
            return Box(longList(), Button("over it", Modifier{counts}.size(200, 100)));
        }));
        CHECK(scrolledByPress(scene, "list") == 0);
        CHECK(clicks.value() == 1);
    }
    {
        test::Scene scene(elementRoot([=]() -> Element {
            return Column(ScrollColumn(Modifier{}.width(200).height(100),
                                       Spacer(Modifier{}.size(10, 95)),
                                       longList()),
                          Button("below", Modifier{counts}.size(200, 100)));
        }));
        CHECK(scrolledByPress(scene, "list") == 0);
        CHECK(clicks.value() == 2);
    }
    {
        test::Scene scene(elementRoot([=]() -> Element {
                              return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                                         longList(),
                                         Spacer(Modifier{}.weight(1)),
                                         SidePanel(State<bool>(true),
                                                   {.width = 250, .mode = SidePanelMode::Overlay},
                                                   [] { return Text("panel"); }));
                          }),
                          400,
                          300);
        CHECK(scrolledByPress(scene, "list") == 0);
    }
    std::printf("ok: a covered scrollbar takes no press\n");
}

} // namespace

// Precision touchpads send small fractions of a notch. They must add up to the
// same distance as whole notches, and a change of direction starts fresh.
// (Regression: the host rounded each of them down to nothing.)
static void test_fractional_wheel() {
    Composer comp([](ComposeScope& s) {
        ScrollColumn(s, Modifier{}.width(200).height(100), [](ComposeScope& c) {
            for (int i = 0; i < 20; ++i) Spacer(c, Modifier{}.size(100, 50));
        });
    });
    comp.setViewport(200, 100);
    comp.update();
    auto* sc = static_cast<ScrollColumnNode*>(comp.rootNode());
    for (int i = 0; i < 120; ++i) comp.handleMouseWheel(50, 50, -1.f / 120.f);
    CHECK(sc->scrollY >= 47 && sc->scrollY <= 48);   // one notch, 0.4 DIP each
    const int before = sc->scrollY;
    comp.handleMouseWheel(50, 50, -0.01f);
    CHECK(sc->scrollY == before);                    // less than a DIP: carried
    comp.handleMouseWheel(50, 50, 0.5f);
    CHECK(sc->scrollY == before - 24);               // and dropped on reversal
}

// A page with a list in it, and a panel with a list of its own over the page.
static void test_wheel_goes_on_to_what_is_around() {
    const auto tall = [](const char* key, int height) {
        return Box(Modifier{}.key(key).size(80, height));
    };
    test::Scene scene(elementRoot([tall]() -> Element {
                          return Box(
                              ScrollColumn(Modifier{}.key("page").size(300, 200),
                                           ScrollColumn(Modifier{}.key("list").size(100, 100),
                                                        tall("in the list", 140)),
                                           ScrollColumn(Modifier{}.key("short").size(100, 50),
                                                        tall("in the short one", 20)),
                                           tall("below", 400)),
                              ScrollColumn(Modifier{}.key("panel").size(60, 200).align(
                                               Alignment::TopEnd),
                                           tall("in the panel", 210)));
                      }),
                      300,
                      200);
    const auto top = [&scene](const char* key) { return scene.node(key)->bounds.y; };
    const auto wheel = [&scene](int x, int y, float notches) {
        scene.composer.handleMouseWheel(x, y, notches);
        scene.frame();
    };
    wheel(20, 20, -1);
    CHECK(top("in the list") == -40);   // to its end
    CHECK(top("list") == 0);
    wheel(20, 20, -1);
    CHECK(top("list") == -48);          // then the page
    wheel(20, 20, 1);                   // back: the list first
    CHECK(top("list") == -48 && top("in the list") == -48);
    wheel(20, 80, -1);                  // the short list, which has no more to show
    CHECK(top("short") == 100 - 96);
    const int page = top("list");
    wheel(280, 20, -1);
    CHECK(top("in the panel") == -10);
    wheel(280, 20, -1);                 // the panel only lies over the page
    CHECK(top("list") == page);
    CHECK(scene.errors.empty());
    std::printf("ok: a list at its end leaves the wheel to the page around it\n");
}

int main() {
    test_wheel_goes_on_to_what_is_around();
    test_weighted_lists_get_the_space_left();
    test_scroll_viewport_and_clamp();
    test_scroll_places_children_scrolled();
    test_scroll_clips_to_viewport();
    test_scroll_scrollbar_when_overflow();
    test_scroll_room_for_the_scrollbar();
    test_scroll_no_overflow_no_scroll();
    test_scrollrow_viewport_and_hwheel();
    test_scrollrow_places_children_scrolled();
    test_scrollrow_clips();
    test_scrollbar_drag_vertical();
    test_scrollbar_drag_horizontal();
    test_scroll_drag_short_track();
    test_scroll_drag_survives_viewport_shrink();
    test_fractional_wheel();
    test_scrollrow_drag_short_track();
    test_covered_scrollbar_takes_no_press();
    std::printf("Scroll tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
