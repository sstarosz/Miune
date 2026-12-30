// Miune — visual/golden integration tests.
//
// Renders the scene with the software RasterCanvas (no GPU, no window) into a
// pixel buffer, then:
//   - compares it against stored golden PNGs (tests/visual/golden/) — run with
//     --update to (re)generate them, and
//   - makes paint-level assertions (exact pixels + the recorded draw ops).
//
// This is what catches "the bar moved but the pixels didn't" style regressions
// (like the startSectionCoroutine/TLS recomposition bug) before you ever open a
// window.

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/plot.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"
#include "visual_harness.hpp"

using namespace miune;
using miune::visualtest::RasterCanvas;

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

// ---------------------------------------------------------------------------
// Tree walking helpers (same as dsl_tests.cpp)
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

// ---------------------------------------------------------------------------
// The scene under test — mirrors the demo's ProgressCard (full-width track +
// fraction fill, % text).
// ---------------------------------------------------------------------------
static Element ProgressScene(State<float> progress) {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::surface).cornerRadius(12)
                  .border(Colors::border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Progress",
                 {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string((int)(progress * 100.f)) + "%",
                 {.font = Font{"Segoe UI", 13}, .color = Colors::textSecondary})
        ),
        Spacer(Modifier{}.size(0, 10)),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(Colors::trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(progress).height(10)
                          .background(Colors::primary).cornerRadius(5))
        )
    );
}

static void render(Composer& comp, RasterCanvas& cv) {
    cv.beginFrame();   // clears the pixel buffer
    comp.draw(cv);
    cv.endFrame();
}

// ---------------------------------------------------------------------------
// PNG round-trip: the golden writer must produce files our reader can parse.
// ---------------------------------------------------------------------------
static void test_png_roundtrip() {
    RasterCanvas cv;
    cv.resize(16, 8);
    cv.beginFrame();
    cv.fillRect(Rect{0, 0, 16, 8}, Colors::primary);
    cv.fillRect(Rect{4, 2, 6, 4}, Colors::success.withAlpha(128));
    const std::vector<uint32_t> a = cv.pixels;

    const std::string tmp = "tests/visual/golden/_roundtrip_tmp.png";
    CHECK(miune::visualtest::png::writePng(tmp, cv.width, cv.height, a.data()));
    std::vector<uint32_t> b;
    int w = 0, h = 0;
    CHECK(miune::visualtest::png::readPng(tmp, w, h, b));
    std::remove(tmp.c_str());
    CHECK(w == 16 && h == 8);
    CHECK(b == a);
    std::printf("ok: PNG round-trip\n");
}

// ---------------------------------------------------------------------------
// Golden snapshots of the progress bar at 0%, 50%, 100%.
// ---------------------------------------------------------------------------
static void test_progress_goldens() {
    RasterCanvas cv;
    cv.resize(400, 120);
    State<float> p = State(0.0f);
    Composer comp(elementRoot([p]() -> Element { return ProgressScene(p); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);

    p = 0.0f;
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("progress_0", cv));

    p = 0.5f;
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("progress_50", cv));

    p = 1.0f;
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("progress_100", cv));
    std::printf("ok: progress goldens (0/50/100%%)\n");
}

// ---------------------------------------------------------------------------
// At 50% the fill covers exactly the left half of the track, and the pixels
// say so: primary on the left edge, trackOff on the right edge.
// ---------------------------------------------------------------------------
static void test_progress_fill_half_pixels() {
    RasterCanvas cv;
    cv.resize(400, 120);
    State<float> p = State(0.0f);
    Composer comp(elementRoot([p]() -> Element { return ProgressScene(p); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    p = 0.5f;
    comp.update();
    render(comp, cv);

    Node* track = nullptr;
    Node* fill = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::Box && n.mod.background_) {
            if (n.mod.background_->color.toARGB() == Colors::trackOff.toARGB()) track = &n;
            if (n.mod.background_->color.toARGB() == Colors::primary.toARGB()) fill = &n;
        }
        return false;
    });
    CHECK(track != nullptr);
    CHECK(fill != nullptr);
    if (track && fill) {
        CHECK(fill->bounds.x == track->bounds.x);          // left-aligned
        CHECK(fill->bounds.w == track->bounds.w / 2);      // 50% of the track
        CHECK(fill->bounds.h == 10);
        const int midY = track->bounds.y + track->bounds.h / 2;
        CHECK(EXPECT_PIXEL(cv, track->bounds.x + 2, midY, Colors::primary));
        CHECK(EXPECT_PIXEL(cv, track->bounds.right() - 2, midY, Colors::trackOff));
    }
    std::printf("ok: progress fill = half the track (bounds + pixels)\n");
}

// ---------------------------------------------------------------------------
// Writing progress must change the actual rendered pixels — the regression
// that broke the demo (progress changed but ProgressCard never recomposed).
// ---------------------------------------------------------------------------
static void test_progress_animation_changes_pixels() {
    RasterCanvas cv;
    cv.resize(400, 120);
    State<float> p = State(0.0f);
    Composer comp(elementRoot([p]() -> Element { return ProgressScene(p); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    render(comp, cv);
    const std::vector<uint32_t> frame0 = cv.pixels;

    p = 0.5f;
    comp.update();
    render(comp, cv);
    const std::vector<uint32_t> frame1 = cv.pixels;
    CHECK(frame0 != frame1);
    std::printf("ok: progress write changes rendered pixels\n");
}

// ---------------------------------------------------------------------------
// Paint-log assertions (Tier 1): the recorded draw ops contain the card
// backdrop, the gray track, the blue fill, and the "%" text.
// ---------------------------------------------------------------------------
static void test_progress_paint_ops() {
    RasterCanvas cv;
    cv.resize(400, 120);
    State<float> p = State(0.0f);
    Composer comp(elementRoot([p]() -> Element { return ProgressScene(p); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    p = 0.5f;
    comp.update();
    render(comp, cv);

    bool sawCard = false, sawTrack = false, sawFill = false, sawPct = false;
    for (const auto& op : cv.ops) {
        if (op.rfind("fillRound", 0) == 0 && op.find("#FFFFFF") != std::string::npos)
            sawCard = true;                     // surface backdrop
        if (op.rfind("fillRound", 0) == 0 && op.find("#C9C9CE") != std::string::npos)
            sawTrack = true;                    // trackOff
        if (op.rfind("fillRound", 0) == 0 && op.find("#0067C0") != std::string::npos)
            sawFill = true;                     // primary fill
        if (op.rfind("text[50%]", 0) == 0) sawPct = true;
    }
    CHECK(sawCard);
    CHECK(sawTrack);
    CHECK(sawFill);
    CHECK(sawPct);
    std::printf("ok: paint ops for card/track/fill/text\n");
}

// ---------------------------------------------------------------------------
// Dark theme — a demo-style card built entirely from theme defaults and
// rendered under WithTheme(Theme::Dark(), ...). Regression guard for "the
// background switched but the widgets inside stayed light": every widget
// (card surface, border, text, button) must resolve from the dark palette.
// ---------------------------------------------------------------------------
static Element DarkCard() {
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Dark card", {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 8)),
        Button("Go")
    );
}

static Element DarkThemeScene() {
    return WithTheme(Theme::Dark(), DarkCard);
}

static void test_dark_theme() {
    RasterCanvas cv;
    cv.resize(300, 120);
    Composer comp(elementRoot([]() -> Element { return DarkThemeScene(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 120);
    comp.update();
    render(comp, cv);

    // Golden: the whole subtree renders with the dark palette.
    CHECK(EXPECT_GOLDEN("theme_dark", cv));

    // The card surface pixel is the dark surface — not the light palette's.
    Node* card = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::Column && n.mod.background_) {
            card = &n;
            return true;
        }
        return false;
    });
    CHECK(card != nullptr);
    if (card) {
        // Sample the bottom padding area — pure card surface, away from the
        // border, the title text, and the button row.
        const int sampleY = card->bounds.bottom() - 8;
        CHECK(EXPECT_PIXEL(cv, card->bounds.x + 20, sampleY, Theme::Dark().surface));
        CHECK(Theme::Dark().surface != Colors::surface);   // they really differ
    }
    std::printf("ok: dark theme renders themed card pixels\n");
}

// ---------------------------------------------------------------------------
// Text input — a field next to its label; goldens for unfocused / focused
// (caret + accent border) / typed states, plus a clipping check: long text
// must never paint outside the field's bounds.
// ---------------------------------------------------------------------------
static Element TextFieldScene(State<std::string> v) {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::background).padding(16),
        Text("Name", {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
        Spacer(Modifier{}.size(0, 6)),
        TextField(v, Modifier{}.fillMaxWidth())
    );
}

static void test_text_field_goldens() {
    RasterCanvas cv;
    cv.resize(320, 90);
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element { return TextFieldScene(v); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 90);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("text_field", cv));

    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextField) {
            f = &n;
            return true;
        }
        return false;
    });
    CHECK(f != nullptr);
    if (f) {
        comp.handleMouseDown(f->bounds.x + f->bounds.w / 2,
                             f->bounds.y + f->bounds.h / 2);
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("text_field_focused", cv));

        comp.handleText("Hi");
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("text_field_typed", cv));
        CHECK(v.value() == "Hi");

        // The focused accent border is painted at the field's edge.
        CHECK(EXPECT_PIXEL(cv, f->bounds.x + 1, f->bounds.y + 1,
                           Theme::Light().primary));
    }
    std::printf("ok: text field goldens (plain/focused/typed)\n");
}

// Long text in a narrow field must be clipped to the field's bounds — no
// glyph pixels outside (the canvas clip is honored end-to-end).
static void test_text_field_clips() {
    RasterCanvas cv;
    cv.resize(160, 60);
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().fillMaxHeight()
                      .background(Colors::background).padding(4),
            TextField(v, Modifier{}.width(80)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(160, 60);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextField) {
            f = &n;
            return true;
        }
        return false;
    });
    CHECK(f != nullptr);
    if (!f) return;
    comp.handleMouseDown(f->bounds.x + f->bounds.w / 2,
                         f->bounds.y + f->bounds.h / 2);
    // ~112 px of text into an 80 px field.
    comp.handleText("abcdefghijklmnop");
    comp.update();
    render(comp, cv);
    CHECK(v.value() == "abcdefghijklmnop");
    // Text color must not appear just outside the field's right edge at the
    // text's vertical center (the glyphs are clipped away).
    const int textY = f->bounds.y + TextFieldNode::kPadV + 7;
    CHECK(EXPECT_PIXEL(cv, f->bounds.right() + 2, textY, Colors::background));
    std::printf("ok: text field clips long text to its bounds\n");
}

// ---------------------------------------------------------------------------
// TextArea — multi-line: goldens for empty / focused / typed (wrapped) text.
// ---------------------------------------------------------------------------
static Element TextAreaScene(State<std::string> v) {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::background).padding(16),
        Text("Notes", {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
        Spacer(Modifier{}.size(0, 6)),
        TextArea(v, Modifier{}.fillMaxWidth().height(90))
    );
}

static void test_text_area_golden() {
    RasterCanvas cv;
    cv.resize(320, 160);
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element { return TextAreaScene(v); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 160);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("text_area", cv));

    Node* a = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            a = &n;
            return true;
        }
        return false;
    });
    CHECK(a != nullptr);
    if (a) {
        comp.handleMouseDown(a->bounds.x + a->bounds.w / 2,
                             a->bounds.y + a->bounds.h / 2);
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("text_area_focused", cv));
        comp.handleText("The quick brown fox jumps over the lazy dog.");
        comp.handleKeyDown(Key::Enter);
        comp.handleText("Second line of the notes.");
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("text_area_typed", cv));
        CHECK(v.value().find('\n') != std::string::npos);
    }
    std::printf("ok: text area goldens (empty/focused/typed)\n");
}

// ---------------------------------------------------------------------------
// ScrollColumn — a scrollable list: goldens for the top and scrolled views,
// plus a pixel check that off-viewport content is clipped.
// ---------------------------------------------------------------------------
static Element ScrollScene() {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::background).padding(16),
        Text("Scrollable list",
             {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
        Spacer(Modifier{}.size(0, 6)),
        ScrollColumn(
            Modifier{}.fillMaxWidth().height(100)
                      .background(Colors::surface).cornerRadius(8)
                      .border(Colors::border),
            For(10, [](int i) -> Element {
                return Text("Item " + std::to_string(i + 1),
                            {.font = Font{"Segoe UI", 13}, .color = Colors::text},
                            Modifier{}.padding(6, 4));
            }))
    );
}

static void test_scroll_golden() {
    RasterCanvas cv;
    cv.resize(320, 170);
    Composer comp(elementRoot([]() -> Element { return ScrollScene(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 170);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("scroll_column", cv));

    Node* sc = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollColumn) {
            sc = &n;
            return true;
        }
        return false;
    });
    CHECK(sc != nullptr);
    if (sc) {
        // Off-viewport content (item 10 at ~190px content) is clipped: the
        // area below the viewport stays background.
        const int below = sc->bounds.y + sc->bounds.h + 10;
        CHECK(EXPECT_PIXEL(cv, sc->bounds.x + 20, below, Colors::background));
        // Wheel down and render the scrolled view.
        comp.handleMouseWheel(sc->bounds.x + 10, sc->bounds.y + 10, -4);
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("scroll_column_scrolled", cv));
    }
    std::printf("ok: scroll column goldens (top/scrolled) + clip\n");
}

// ---------------------------------------------------------------------------
// Slider — track + fill + thumb: goldens for two values.
// ---------------------------------------------------------------------------
static Element SliderScene(State<float> v) {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::background).padding(16),
        Text("Volume", {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
        Spacer(Modifier{}.size(0, 10)),
        Slider(v, Modifier{}.fillMaxWidth())
    );
}

static void test_slider_golden() {
    RasterCanvas cv;
    cv.resize(320, 90);
    State<float> v = State(0.3f);
    Composer comp(elementRoot([v]() -> Element { return SliderScene(v); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 90);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("slider_30", cv));

    v = 0.8f;
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("slider_80", cv));
    std::printf("ok: slider goldens (30%%/80%%)\n");
}

// ---------------------------------------------------------------------------
// ScrollRow — horizontal viewport: goldens for the top and a scrolled view.
// ---------------------------------------------------------------------------
static Element ScrollRowScene() {
    return Column(
        Modifier{}.fillMaxWidth().background(Colors::background).padding(16),
        Text("Palette",
             {.font = Font{"Segoe UI", 14, FontWeight::SemiBold}, .color = Colors::text}),
        Spacer(Modifier{}.size(0, 10)),
        ScrollRow(
            Modifier{}.fillMaxWidth().height(44).background(Colors::surface)
                      .cornerRadius(8).border(Colors::border),
            For(20, [](int i) -> Element {
                return Box(
                    Modifier{}.size(40, 40).cornerRadius(6)
                              .background(Color::fromHex(
                                  0xFF000000u |
                                  static_cast<uint32_t>((i * 41) % 0xFFFFFF))),
                    Text(""));
            }))
    );
}

static void test_scrollrow_golden() {
    RasterCanvas cv;
    cv.resize(320, 110);
    Composer comp(elementRoot([]() -> Element { return ScrollRowScene(); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 110);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("scroll_row", cv));

    Node* sr = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::ScrollRow) {
            sr = &n;
            return true;
        }
        return false;
    });
    CHECK(sr != nullptr);
    if (sr) {
        // The last swatch (20 * 40 = 800px content) is clipped away.
        CHECK(EXPECT_PIXEL(cv, sr->bounds.x + sr->bounds.w + 12,
                           sr->bounds.y + 8, Colors::background));
        comp.handleMouseWheel(sr->bounds.x + 10, sr->bounds.y + 10, -6, true);
        comp.update();
        render(comp, cv);
        CHECK(EXPECT_GOLDEN("scroll_row_scrolled", cv));
    }
    std::printf("ok: scroll row goldens (top/scrolled) + clip\n");
}

// ---------------------------------------------------------------------------
// DrawArea: what onDraw draws lands at the element, and drawing beyond the
// element's edges does not reach the pixels around it.
// ---------------------------------------------------------------------------
static void test_draw_area_golden() {
    RasterCanvas cv;
    cv.resize(200, 120);
    Composer comp(elementRoot([]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background)
                      .padding(20),
            DrawArea(Modifier{}.fillMaxWidth().height(80).background(Colors::surface)
                               .border(Colors::border),
                     [](DrawScope& d) {
                         const float w = static_cast<float>(d.width());
                         const float h = static_cast<float>(d.height());
                         d.fillRect({-30, d.height() - 20, 60, 100}, Colors::success);
                         d.drawPolyline({{0.f, h}, {w / 2.f, h / 4.f}, {w, h / 2.f}},
                                        Colors::primary, 2.f);
                         d.drawPoints({{w / 2.f, h / 4.f}, {w, h / 2.f}},
                                      Colors::danger, 5.f);
                     }));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(200, 120);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("draw_area", cv));
    CHECK(EXPECT_PIXEL(cv, 100, 40, Colors::danger));      // the point in the middle
    CHECK(EXPECT_PIXEL(cv, 45, 90, Colors::success));      // inside, bottom left
    CHECK(EXPECT_PIXEL(cv, 10, 90, Colors::background));   // left of the element
    CHECK(EXPECT_PIXEL(cv, 45, 110, Colors::background));  // below it
    CHECK(EXPECT_PIXEL(cv, 182, 60, Colors::background));  // right of it
    std::printf("ok: draw area golden + clip\n");
}

// ---------------------------------------------------------------------------
// Transforms: the same small drawing as is, zoomed and rotated. Widths, radii,
// images, text and the clip follow the transform.
// ---------------------------------------------------------------------------
static void test_transform_golden() {
    RasterCanvas cv;
    cv.resize(240, 100);
    const Bitmap img(2, 2, {255, 0, 0, 255, 0, 255, 0, 255,
                           0, 0, 255, 255, 255, 255, 255, 255});
    Composer comp(elementRoot([img]() -> Element {
        auto shape = [img](DrawScope& d) {   // 20 x 20
            d.fillRect({0, 0, 20, 20}, Colors::surface);
            d.fillRoundedRect({1.5f, 1.5f, 8, 8}, 2.f, Colors::primary);
            d.drawImage(img, {12, 2, 6, 6});
            d.drawPolyline({{2.f, 18.f}, {18.f, 12.f}}, Colors::danger, 1.f);
            d.drawPoints({{5.f, 14.f}}, Colors::success, 2.f);
            d.pushClip({10, 10, 4, 4});
            d.fillRect({0, 0, 20, 20}, Colors::text);
            d.popClip();
            d.drawText("N", Font{}, Colors::text, 13, 8);
        };
        return DrawArea(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background),
            [shape](DrawScope& d) {
                const Affine2D views[] = {
                    Affine2D::translate(10.f, 10.f),
                    Affine2D::translate(50.f, 10.f) * Affine2D::scale(4.f),
                    Affine2D::translate(190.f, 50.f) * Affine2D::rotate(30.f) *
                        Affine2D::scale(3.f) * Affine2D::translate(-10.f, -10.f)};
                for (const Affine2D& view : views) {
                    d.pushTransform(view);
                    shape(d);
                    d.popTransform();
                }
            });
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(240, 100);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("transform", cv));
    CHECK(EXPECT_PIXEL(cv, 15, 15, Colors::primary));      // as is
    CHECK(EXPECT_PIXEL(cv, 70, 30, Colors::primary));      // zoomed
    CHECK(EXPECT_PIXEL(cv, 91, 51, Colors::text));         // its clip: 90..106
    CHECK(EXPECT_PIXEL(cv, 88, 46, Colors::surface));      // outside of it
    std::printf("ok: transform golden\n");
}

// ---------------------------------------------------------------------------
// Polygons and meshes: a shape that bends inwards, and land with a lake and an
// island in it, as is and through a transform.
// ---------------------------------------------------------------------------
static void test_polygon_golden() {
    RasterCanvas cv;
    cv.resize(200, 100);
    const Mesh land = Mesh::polygons({{{0, 0}, {30, 4}, {34, 30}, {16, 36}, {2, 28}},
                                      {{8, 8}, {26, 10}, {24, 26}, {9, 24}},
                                      {{14, 14}, {20, 15}, {16, 20}}});
    Composer comp(elementRoot([land]() -> Element {
        return DrawArea(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background),
            [land](DrawScope& d) {
                d.fillPolygon({{10, 10}, {40, 10}, {25, 25}, {40, 40}, {10, 40}},
                              Colors::primary);
                d.pushTransform(Affine2D::translate(50.f, 10.f));
                d.drawMesh(land, Colors::success);
                d.popTransform();
                d.pushTransform(Affine2D::translate(140.f, 2.f) * Affine2D::rotate(25.f) *
                                Affine2D::scale(2.f));
                d.drawMesh(land, Colors::danger);
                d.popTransform();
            });
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(200, 100);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("polygon", cv));
    CHECK(EXPECT_PIXEL(cv, 15, 25, Colors::primary));
    CHECK(EXPECT_PIXEL(cv, 35, 25, Colors::background));   // where it bends in
    CHECK(EXPECT_PIXEL(cv, 55, 20, Colors::success));      // land
    CHECK(EXPECT_PIXEL(cv, 60, 30, Colors::background));   // lake
    CHECK(EXPECT_PIXEL(cv, 66, 26, Colors::success));      // island
    std::printf("ok: polygon golden\n");
}

// ---------------------------------------------------------------------------
// Strokes: every corner and end, dashes, rings, circles and arcs.
// ---------------------------------------------------------------------------
static void test_stroke_golden() {
    RasterCanvas cv;
    cv.resize(260, 190);
    Composer comp(elementRoot([]() -> Element {
        return DrawArea(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background),
            [](DrawScope& d) {
                const std::vector<Point> zigzag = {{0, 25}, {18, 0}, {30, 25}, {36, 2}, {42, 25}};
                float y = 12.f;
                for (StrokeJoin join : {StrokeJoin::Miter, StrokeJoin::Round, StrokeJoin::Bevel}) {
                    float x = 12.f;
                    for (StrokeCap cap : {StrokeCap::Butt, StrokeCap::Round, StrokeCap::Square}) {
                        d.pushTransform(Affine2D::translate(x, y));
                        d.drawPolyline(zigzag, Colors::primary.withAlpha(128),
                                       {.width = 7, .join = join, .cap = cap});
                        d.popTransform();
                        x += 60.f;
                    }
                    d.strokePolygon({{x, y}, {x + 45, y + 5}, {x + 30, y + 28}}, Colors::danger,
                                    {.width = 4, .dash = {9, 5}, .join = join});
                    y += 42.f;
                }
                d.drawPolyline({{12, 140}, {120, 146}}, Colors::text, {.width = 3, .dash = {10, 5}});
                d.drawPolyline({{12, 155}, {120, 161}}, Colors::text,
                               {.width = 5, .dash = {0, 9}, .cap = StrokeCap::Round});
                d.strokeCircle({145, 158}, 18, Colors::success, {.width = 3});
                d.strokeCircle({190, 158}, 18, Colors::success, {.width = 3, .dash = {7, 4}});
                d.strokeArc({235, 158}, 18, -90, 240, Colors::success, {.width = 5});
            });
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(260, 190);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("stroke", cv));
    CHECK(EXPECT_PIXEL(cv, 161, 158, Colors::success));      // the circle's line
    CHECK(EXPECT_PIXEL(cv, 145, 158, Colors::background));   // and its inside
    CHECK(EXPECT_PIXEL(cv, 235, 140, Colors::success));      // the arc starts at the top
    CHECK(EXPECT_PIXEL(cv, 225, 143, Colors::background));   // and goes clockwise
    std::printf("ok: stroke golden\n");
}

// ---------------------------------------------------------------------------
// LinePlot: axes, legend, a rolling window, a gap, and a fixed axis that cuts
// a line off.
// ---------------------------------------------------------------------------
static void test_line_plot_golden() {
    RasterCanvas cv;
    cv.resize(320, 300);
    Composer comp(elementRoot([]() -> Element {
        PlotSeries wave{.label = "Wave"}, ramp{.label = "Ramp"};
        for (int i = 0; i <= 100; ++i) {
            const double x = i * 0.5;
            const bool gap = i > 70 && i < 80;
            wave.points.push_back({x, gap ? std::nan("") : 8.0 * std::sin(x * 0.4)});
            ramp.points.push_back({x, x * 0.3 - 10.0});
        }
        return Column(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::surface).padding(10),
            LinePlot({wave, ramp}, {.window = 30}, Modifier{}.fillMaxWidth().weight(1)),
            Spacer(Modifier{}.size(0, 10)),
            LinePlot({wave}, {.minY = 0, .maxY = 5}, Modifier{}.fillMaxWidth().weight(1)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(320, 300);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("line_plot", cv));
    std::printf("ok: line plot golden\n");
}

// ---------------------------------------------------------------------------
// Choice widgets: one of each, and the open list of a dropdown over what comes
// below it and past the edge of its scroll container.
// ---------------------------------------------------------------------------
static void test_choice_golden() {
    RasterCanvas cv;
    cv.resize(260, 220);
    State<int> a = State(1), b = State(2);
    Composer comp(elementRoot([a, b]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background).padding(10),
            SegmentedButtons(a, {"1x", "10x", "100x"}),
            Spacer(Modifier{}.size(0, 10)),
            ScrollColumn(Modifier{}.fillMaxWidth().height(40),
                         Dropdown(b, {"Tug", "Ferry", "Tanker", "Trawler"})),
            RadioGroup(a, {"Calm", "Windy", "Stormy"}));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(260, 220);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("choice", cv));
    comp.handleMouseDown(20, 60);
    comp.handleMouseUp(20, 60);
    comp.handleKeyDown(Key::Up);
    comp.update();
    render(comp, cv);
    CHECK(comp.popupNode() != nullptr);
    CHECK(EXPECT_GOLDEN("choice_open", cv));
    std::printf("ok: choice goldens (closed/open)\n");
}

// ---------------------------------------------------------------------------
// Image: a 4 x 2 bitmap (red and blue on the left, green and yellow on the
// right) in four 50 x 50 elements, one for each ContentScale.
// ---------------------------------------------------------------------------
static void test_image_golden() {
    const Color R = Colors::danger, G = Colors::success, B = Colors::primary,
                Y = Color{0xF2, 0xA6, 0x00};
    std::vector<std::uint8_t> px;
    for (Color c : {R, R, G, G, B, B, Y, Y}) px.insert(px.end(), {c.r, c.g, c.b, c.a});
    const Bitmap bmp(4, 2, std::move(px));
    RasterCanvas cv;
    cv.resize(250, 70);
    Composer comp(elementRoot([bmp]() -> Element {
        auto box = [&](ContentScale s) {
            return Image(bmp, s, Modifier{}.size(50, 50).background(Colors::surface));
        };
        return Row(Modifier{}.fillMaxWidth().fillMaxHeight().background(Colors::background)
                       .padding(10),
                   box(ContentScale::Fit), Spacer(Modifier{}.size(10, 0)),
                   box(ContentScale::Crop), Spacer(Modifier{}.size(10, 0)),
                   box(ContentScale::FillBounds), Spacer(Modifier{}.size(10, 0)),
                   box(ContentScale::None));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(250, 70);
    comp.update();
    render(comp, cv);
    CHECK(EXPECT_GOLDEN("image", cv));
    // Fit: 50 x 25 in the middle, the surface above and below it.
    CHECK(EXPECT_PIXEL(cv, 15, 15, Colors::surface));
    CHECK(EXPECT_PIXEL(cv, 15, 27, R));
    CHECK(EXPECT_PIXEL(cv, 55, 42, Y));
    // Crop: 100 x 50, its middle shown.
    CHECK(EXPECT_PIXEL(cv, 75, 15, R));
    CHECK(EXPECT_PIXEL(cv, 115, 55, Y));
    CHECK(EXPECT_PIXEL(cv, 65, 15, Colors::background));    // cut off on the left
    CHECK(EXPECT_PIXEL(cv, 125, 55, Colors::background));   // and on the right
    // FillBounds: stretched.
    CHECK(EXPECT_PIXEL(cv, 135, 15, R));
    CHECK(EXPECT_PIXEL(cv, 175, 55, Y));
    // None: 4 x 2 in the middle.
    CHECK(EXPECT_PIXEL(cv, 213, 34, R));
    CHECK(EXPECT_PIXEL(cv, 216, 35, Y));
    CHECK(EXPECT_PIXEL(cv, 200, 20, Colors::surface));
    std::printf("ok: image golden (fit, crop, fill, none)\n");
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--update") miune::visualtest::g_updateGoldens = true;
    }
    test_png_roundtrip();
    test_progress_goldens();
    test_progress_fill_half_pixels();
    test_progress_animation_changes_pixels();
    test_progress_paint_ops();
    test_dark_theme();
    test_text_field_goldens();
    test_text_field_clips();
    test_text_area_golden();
    test_scroll_golden();
    test_slider_golden();
    test_scrollrow_golden();
    test_draw_area_golden();
    test_transform_golden();
    test_polygon_golden();
    test_stroke_golden();
    test_choice_golden();
    test_image_golden();
    test_line_plot_golden();

    std::printf("\nVisual tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
