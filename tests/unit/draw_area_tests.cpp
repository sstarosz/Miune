// Miune — headless tests for DrawArea / DrawScope (custom drawing).
//
// onDraw sees local coordinates and the element's own size, cannot draw
// outside of the element, and draws again when a State it reads changes.

#include <cstdio>
#include <stdexcept>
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

std::string str(const Rect& r) {
    return std::to_string(r.x) + "," + std::to_string(r.y) + " " +
           std::to_string(r.w) + "x" + std::to_string(r.h);
}
std::string str(const std::vector<Point>& pts) {
    std::string s;
    for (const Point& p : pts) {
        s += " " + std::to_string(static_cast<int>(p.x)) + "," +
             std::to_string(static_cast<int>(p.y));
    }
    return s;
}
std::string str(const Affine2D& m) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "%g %g %g %g %g %g", m.a, m.b, m.c, m.d, m.tx, m.ty);
    return buf;
}

// Records every call with its canvas coordinates.
struct RecordingCanvas : Canvas {
    std::vector<std::string> ops;
    std::vector<Color> colors;   // of the fillRect calls
    int clipDepth = 0;
    bool underflow = false;

    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect& r) override {
        ops.push_back("clip " + str(r));
        ++clipDepth;
    }
    void popClip() override {
        ops.push_back("unclip");
        if (--clipDepth < 0) underflow = true;
    }
    void fillRect(const Rect& r, Color c) override {
        ops.push_back("rect " + str(r));
        colors.push_back(c);
    }
    void fillRoundedRect(const Rect& r, float, Color) override {
        ops.push_back("round " + str(r));
    }
    void strokeRoundedRect(const Rect& r, float, float, Color) override {
        ops.push_back("stroke " + str(r));
    }
    void drawText(std::string_view t, const Font&, Color, int x, int y) override {
        ops.push_back("text " + std::string(t) + " " + std::to_string(x) + "," +
                      std::to_string(y));
    }
    void drawImage(const Bitmap&, const Rect& dest, float, float, float) override {
        ops.push_back("image " + str(dest));
    }
    void drawPolyline(const std::vector<Point>& pts, Color, float) override {
        ops.push_back("line" + str(pts));
    }
    using Canvas::drawPolyline;
    void drawPoints(const std::vector<Point>& pts, Color, float) override {
        ops.push_back("points" + str(pts));
    }
    void drawMesh(const Mesh& mesh, Color) override {
        ops.push_back("mesh" + str(mesh.vertices()));
    }

protected:
    void transformChanged() override { ops.push_back("transform " + str(transform())); }
};

using Ops = std::vector<std::string>;

// A composition on a 400x200 viewport and what it draws.
struct Scene {
    RecordingCanvas cv;
    Composer comp;

    explicit Scene(Composer::RootFn root) : comp(std::move(root)) {
        comp.setMeasureCanvas(&cv);
        comp.setViewport(400, 200);
    }
    // One host frame. Returns false when there was nothing to repaint.
    bool frame() {
        cv.ops.clear();
        cv.colors.clear();
        if (!comp.update()) return false;
        comp.draw(cv);
        return true;
    }
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_local_coordinates() {
    const Bitmap img(1, 1, {255, 255, 255, 255});
    Scene s(elementRoot([img]() -> Element {
        return Column(
            Modifier{}.padding(10, 20),
            DrawArea(Modifier{}.size(100, 50), [img](DrawScope& d) {
                CHECK(d.width() == 100 && d.height() == 50);
                d.fillRect({0, 0, d.width(), d.height()}, Colors::white);
                d.fillRoundedRect({1, 2, 3, 4}, 1.f, Colors::white);
                d.strokeRoundedRect({5, 6, 7, 8}, 1.f, 1.f, Colors::white);
                d.drawText("hi", Font{}, Colors::text, 3, 4);
                d.drawImage(img, {2, 2, 10, 10});
                d.drawPolyline({{0.f, 0.f}, {100.f, 50.f}}, Colors::text, 1.f);
                d.drawPoints({{50.f, 25.f}}, Colors::text, 2.f);
            }));
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 10,20 100x50", "rect 10,20 100x50",
                           "round 11,22 3x4", "stroke 15,26 7x8",
                           "text hi 13,24", "image 12,22 10x10",
                           "line 10,20 110,70", "points 60,45", "unclip"}));
    std::printf("ok: DrawArea draws in local coordinates, clipped to itself\n");
}

// Padding shrinks the drawing area, the background still covers all of it.
static void test_padding() {
    Scene s(elementRoot([]() -> Element {
        return DrawArea(
            Modifier{}.size(100, 50).padding(1, 2, 3, 4).background(Colors::surface),
            [](DrawScope& d) { d.fillRect({0, 0, d.width(), d.height()}, Colors::text); });
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"rect 0,0 100x50", "clip 1,2 96x44", "rect 1,2 96x44",
                           "unclip"}));
    std::printf("ok: DrawArea draws inside its padding\n");
}

static void test_weight_and_fill() {
    Size seen;
    Scene s(elementRoot([&seen]() -> Element {
        return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                   Spacer(Modifier{}.size(150, 10)),
                   DrawArea(Modifier{}.weight(1).fillMaxHeight(),
                            [&seen](DrawScope& d) { seen = d.size(); }));
    }));
    CHECK(s.frame());
    CHECK(seen.w == 250 && seen.h == 200);
    s.comp.setViewport(300, 100);
    CHECK(s.frame());
    CHECK(seen.w == 150 && seen.h == 100);   // follows a resize
    std::printf("ok: DrawArea takes its size from weight / fill\n");
}

// What is inside a weighted child is laid out for the size the child gets.
static void test_weighted_row_child_content() {
    Size seen;
    Scene s(elementRoot([&seen]() -> Element {
        return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                   Column(Modifier{}.fillMaxWidth().weight(1),
                          DrawArea(Modifier{}.fillMaxWidth().weight(1),
                                   [&seen](DrawScope& d) { seen = d.size(); })),
                   Column(Modifier{}.width(150).fillMaxHeight(), Spacer(Modifier{})));
    }));
    CHECK(s.frame());
    CHECK(seen.w == 250 && seen.h == 200);
    s.comp.setViewport(300, 100);
    CHECK(s.frame());
    CHECK(seen.w == 150 && seen.h == 100);
    std::printf("ok: content of a weighted Row child gets its width\n");
}

static void test_weighted_column_child_content() {
    Size seen;
    Scene s(elementRoot([&seen]() -> Element {
        return Column(Modifier{}.fillMaxWidth().fillMaxHeight(),
                      Spacer(Modifier{}.height(50)),
                      Row(Modifier{}.fillMaxWidth().weight(1),
                          DrawArea(Modifier{}.weight(1).fillMaxHeight(),
                                   [&seen](DrawScope& d) { seen = d.size(); })));
    }));
    CHECK(s.frame());
    CHECK(seen.w == 400 && seen.h == 150);
    std::printf("ok: content of a weighted Column child gets its height\n");
}

static void test_empty_area_is_not_drawn() {
    int calls = 0;
    Scene s(elementRoot([&calls]() -> Element {
        return Column(
            DrawArea(Modifier{}, [&calls](DrawScope&) { ++calls; }),
            DrawArea(Modifier{}.size(10, 10).padding(5), [&calls](DrawScope&) { ++calls; }),
            DrawArea(Modifier{}.size(10, 10), nullptr));
    }));
    CHECK(s.frame());
    CHECK(calls == 0);
    CHECK(s.cv.ops.empty());
    std::printf("ok: DrawArea without a size draws nothing\n");
}

static void test_nested_clips() {
    Scene s(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(10),
            DrawArea(Modifier{}.size(50, 50), [](DrawScope& d) {
                d.popClip();   // unbalanced: must not remove the element's clip
                d.pushClip({5, 5, 10, 10});
                d.popClip();
                d.pushClip({1, 1, 2, 2});   // left open
            }));
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 10,10 50x50", "clip 15,15 10x10", "unclip",
                           "clip 11,11 2x2", "unclip", "unclip"}));
    CHECK(s.cv.clipDepth == 0 && !s.cv.underflow);
    std::printf("ok: DrawScope keeps clips balanced\n");
}

// Local coordinates go through the pushed transform; what the canvas gets is
// that transform moved to the element, and the coordinates as they were given.
static void test_transform() {
    Scene s(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(10, 20),
            DrawArea(Modifier{}.size(100, 50), [](DrawScope& d) {
                d.pushTransform(Affine2D::translate(5.f, 6.f) * Affine2D::scale(2.f));
                d.fillRect({1, 2, 3, 4}, Colors::text);
                d.drawPoints({{7.f, 8.f}}, Colors::text, 1.f);
                d.drawText("hi", Font{}, Colors::text, 3, 4);
                d.pushTransform(Affine2D::translate(1.f, 1.f));
                d.drawPolyline({{0.f, 0.f}, {1.f, 1.f}}, Colors::text, 1.f);
                d.popTransform();
                d.pushClip({0, 0, 9, 9});
                d.popClip();
                d.popTransform();
                d.popTransform();   // unbalanced: ignored
                d.fillRect({1, 2, 3, 4}, Colors::text);
            }));
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 10,20 100x50", "transform 2 0 0 2 15 26",
                           "rect 1,2 3x4", "points 7,8", "text hi 3,4",
                           "transform 2 0 0 2 17 28", "line 0,0 1,1",
                           "transform 2 0 0 2 15 26", "clip 0,0 9x9", "unclip",
                           "transform 1 0 0 1 0 0", "rect 11,22 3x4", "unclip"}));
    std::printf("ok: DrawScope transforms in local coordinates\n");
}

// A polygon is moved to the element like the other primitives; the points of a
// mesh are never touched, so it gets there by a transform.
static void test_polygon_and_mesh() {
    const Mesh mesh = Mesh::polygon({{0, 0}, {4, 0}, {0, 4}});
    Scene s(elementRoot([mesh]() -> Element {
        return Column(
            Modifier{}.padding(10, 20),
            DrawArea(Modifier{}.size(100, 50), [mesh](DrawScope& d) {
                d.fillPolygon({{1, 1}, {5, 1}, {1, 5}}, Colors::text);
                d.drawMesh(mesh, Colors::text);
                d.pushTransform(Affine2D::scale(2.f));
                d.drawMesh(mesh, Colors::text);
                d.popTransform();
            }));
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 10,20 100x50", "mesh 11,21 15,21 11,25",
                           "transform 1 0 0 1 10 20", "mesh 0,0 4,0 0,4",
                           "transform 1 0 0 1 0 0", "transform 2 0 0 2 10 20",
                           "mesh 0,0 4,0 0,4", "transform 1 0 0 1 0 0", "unclip"}));
    std::printf("ok: DrawScope polygons and meshes\n");
}

static void test_strokes() {
    Scene s(elementRoot([]() -> Element {
        return Column(
            Modifier{}.padding(10, 20),
            DrawArea(Modifier{}.size(100, 50), [](DrawScope& d) {
                d.drawPolyline({{0, 0}, {10, 0}}, Colors::text, {.width = 2, .dash = {4, 4}});
                d.strokePolygon({{0, 0}, {5, 0}, {0, 5}}, Colors::text);
                d.strokeCircle({20, 20}, 10, Colors::text, {.width = 3});
                d.pushTransform(Affine2D::translate(1.f, 2.f));
                d.drawPolyline({{0, 0}, {10, 0}}, Colors::text, {.dash = {20, 4}});
                d.popTransform();
                d.strokeArc({0, 0}, 0.1f, 0, 1, Colors::text);
            }));
    }));
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 10,20 100x50", "line 10,20 14,20", "line 18,20 20,20",
                           "line 10,20 15,20 10,25 10,20", "stroke 20,30 20x20",
                           "transform 1 0 0 1 11 22", "line 0,0 10,0",
                           "transform 1 0 0 1 0 0", "line 10,20 10,20", "unclip"}));
    std::printf("ok: DrawScope strokes\n");
}

// Transforms left pushed, also by a throw, do not reach the next element.
static void test_open_transforms() {
    Scene s(elementRoot([]() -> Element {
        return Column(
            DrawArea(Modifier{}.size(10, 10), [](DrawScope& d) {
                d.pushTransform(Affine2D::scale(2.f));
                d.pushClip({0, 0, 1, 1});
                d.pushTransform(Affine2D::scale(2.f));
                throw std::runtime_error("boom");
            }),
            DrawArea(Modifier{}.size(10, 10),
                     [](DrawScope& d) { d.pushTransform(Affine2D::scale(3.f)); }),
            Text("after"));
    }));
    s.comp.setErrorHandler([](const std::string&) {});
    CHECK(s.frame());
    CHECK(s.cv.transform() == Affine2D{});
    CHECK(s.cv.clipDepth == 0 && !s.cv.underflow);
    CHECK(!s.cv.ops.empty() && s.cv.ops.back() == "text after 0,20");
    std::printf("ok: DrawScope closes open transforms\n");
}

// A State only read while drawing still recomposes the section that built the
// DrawArea — and no other one — and damages the element's area.
static void test_state_read_in_on_draw() {
    State<int> level = mutableStateOf(10);
    int builds = 0, otherBuilds = 0;
    auto chart = [&]() -> Element {
        ++builds;
        return Column(   // the DrawArea sits in this Column's content group
            DrawArea(Modifier{}.size(100, 50), [level](DrawScope& d) {
                d.fillRect({0, 0, level, 5}, Colors::primary);
            }));
    };
    auto other = [&]() -> Element {
        ++otherBuilds;
        return Text("other");
    };
    Scene s(elementRoot([&]() -> Element { return Column(chart, other); }));
    CHECK(s.frame());
    CHECK(!s.frame());   // idle: reading while drawing must not cause repaints
    Rect dirty;
    s.comp.takeDirtyRegion(dirty);   // the initial damage
    for (int v : {20, 30}) {   // the subscription is renewed by each draw
        level = v;
        CHECK(s.comp.needsRepaint());
        CHECK(s.frame());
        CHECK(s.cv.ops.size() > 1 &&
              s.cv.ops[1] == "rect 0,0 " + std::to_string(v) + "x5");
        CHECK(s.comp.takeDirtyRegion(dirty));
        CHECK(str(dirty) == "0,0 100x50");
    }
    CHECK(builds == 3);
    CHECK(otherBuilds == 1);
    std::printf("ok: a State read in onDraw repaints its section\n");
}

static void test_values_captured_by_composable() {
    State<int> level = mutableStateOf(10);
    Scene s(elementRoot([level]() -> Element {
        const int w = level;
        return DrawArea(Modifier{}.size(100, 50), [w](DrawScope& d) {
            d.fillRect({0, 0, w, 5}, Colors::primary);
        });
    }));
    CHECK(s.frame());
    Node* before = s.comp.rootNode();
    level = 20;
    CHECK(s.frame());
    CHECK(s.comp.rootNode() == before);   // the node is reused ...
    CHECK(s.cv.ops.size() > 1 && s.cv.ops[1] == "rect 0,0 20x5");   // ... with the new onDraw
    std::printf("ok: recomposition replaces onDraw\n");
}

static void test_theme_in_on_draw() {
    State<bool> dark = mutableStateOf(true);
    auto chart = []() -> Element {
        return DrawArea(Modifier{}.size(10, 10), [](DrawScope& d) {
            d.fillRect({0, 0, 10, 10}, currentTheme().primary);
        });
    };
    Scene s(elementRoot([dark, chart]() -> Element {
        return WithTheme(dark ? Theme::Dark() : Theme::Light(), chart);
    }));
    CHECK(s.frame());
    CHECK(s.cv.colors.size() == 1 && s.cv.colors[0] == Theme::Dark().primary);
    dark = false;
    CHECK(s.frame());
    CHECK(s.cv.colors.size() == 1 && s.cv.colors[0] == Theme::Light().primary);
    CHECK(detail::tlsThemeState == nullptr);
    CHECK(detail::tlsCurrentComposer == nullptr);
    std::printf("ok: currentTheme() works in onDraw\n");
}

static void test_throwing_on_draw() {
    State<bool> bad = mutableStateOf(true);
    Scene s(elementRoot([bad]() -> Element {
        return Column(
            DrawArea(Modifier{}.size(10, 10), [bad](DrawScope& d) {
                d.pushClip({0, 0, 1, 1});
                if (bad) throw std::runtime_error("boom");
                d.popClip();
            }),
            Text("after"));
    }));
    std::vector<std::string> errors;
    s.comp.setErrorHandler([&errors](const std::string& e) { errors.push_back(e); });
    CHECK(s.frame());
    CHECK(errors.size() == 1 && errors[0] == "onDraw threw: boom");
    CHECK(s.cv.clipDepth == 0 && !s.cv.underflow);
    CHECK(!s.cv.ops.empty() && s.cv.ops.back() == "text after 0,10");
    CHECK(detail::tlsCurrentComposer == nullptr);
    bad = false;   // read before the throw, so the section recovers
    CHECK(s.frame());
    CHECK(errors.size() == 1);
    std::printf("ok: a throwing onDraw is reported and skipped\n");
}

// The area moves with its scroll container and its drawing with it.
static void test_scrolled() {
    Scene s(elementRoot([]() -> Element {
        return ScrollColumn(
            Modifier{}.size(100, 60),
            DrawArea(Modifier{}.size(50, 200), [](DrawScope& d) {
                CHECK(d.height() == 200);
                d.fillRect({0, 0, 5, 5}, Colors::primary);
            }));
    }));
    CHECK(s.frame());
    s.comp.handleMouseWheel(10, 10, -1.f);
    CHECK(s.frame());
    CHECK(s.cv.ops.size() > 2 && s.cv.ops[1] == "clip 0,-48 50x200" &&
          s.cv.ops[2] == "rect 0,-48 5x5");
    std::printf("ok: DrawArea scrolls with its container\n");
}

static void test_clickable() {
    int clicks = 0;
    Scene s(elementRoot([&clicks]() -> Element {
        return DrawArea(Modifier{}.size(50, 50).clickable([&clicks] { ++clicks; }),
                        [](DrawScope&) {});
    }));
    CHECK(s.frame());
    s.comp.handleMouseDown(10, 10);
    s.comp.handleMouseUp(10, 10);
    CHECK(clicks == 1);
    std::printf("ok: DrawArea takes clickable\n");
}

static void test_classic_api() {
    State<int> w = mutableStateOf(3);
    Scene s([w](ComposeScope& c) {
        Column(c, Modifier{}.padding(4), [w](ComposeScope& cc) {
            DrawArea(cc, Modifier{}.size(20, 20), [w](DrawScope& d) {
                d.fillRect({0, 0, w, 1}, Colors::primary);
            });
        });
    });
    CHECK(s.frame());
    w = 7;
    CHECK(s.frame());
    CHECK((s.cv.ops == Ops{"clip 4,4 20x20", "rect 4,4 7x1", "unclip"}));
    std::printf("ok: DrawArea in the classic API\n");
}

} // namespace

int main() {
    test_local_coordinates();
    test_padding();
    test_weight_and_fill();
    test_weighted_row_child_content();
    test_weighted_column_child_content();
    test_empty_area_is_not_drawn();
    test_nested_clips();
    test_transform();
    test_open_transforms();
    test_polygon_and_mesh();
    test_strokes();
    test_state_read_in_on_draw();
    test_values_captured_by_composable();
    test_theme_in_on_draw();
    test_throwing_on_draw();
    test_scrolled();
    test_clickable();
    test_classic_api();
    std::printf("DrawArea tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
