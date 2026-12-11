// Miune — tests for the drawing geometry: RectF and Affine2D.

#include <cmath>
#include <cstdio>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/geometry.hpp"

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

bool near(float a, float b) { return std::abs(a - b) < 1e-3f; }
bool near(Point p, float x, float y) { return near(p.x, x) && near(p.y, y); }
bool near(const RectF& r, float x, float y, float w, float h) {
    return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
}
bool near(const Affine2D& p, const Affine2D& q) {
    return near(p.a, q.a) && near(p.b, q.b) && near(p.c, q.c) && near(p.d, q.d) &&
           near(p.tx, q.tx) && near(p.ty, q.ty);
}

static void test_rectf() {
    const int width = 10;
    const float x = 0.5f;
    State<int> level = mutableStateOf(7);
    const RectF mixed{x, width / 2, level, 2.5};   // ints, floats and states
    CHECK(near(mixed, 0.5f, 5.f, 7.f, 2.5f));
    const RectF fromRect = Rect{1, 2, 3, 4};
    CHECK(near(fromRect, 1.f, 2.f, 3.f, 4.f));
    CHECK(near(fromRect.right(), 4.f) && near(fromRect.bottom(), 6.f));
    CHECK(fromRect.contains({1.f, 2.f}) && !fromRect.contains({4.f, 3.f}));
    CHECK(RectF{}.empty() && !fromRect.empty());

    CHECK(near(RectF{0, 0, 10, 10}.intersected({5.5f, 8, 10, 10}), 5.5f, 8.f, 4.5f, 2.f));
    CHECK((RectF{0, 0, 10, 10}.intersected({20, 20, 5, 5}).empty()));

    const Rect r = RectF{0.4f, 1.6f, 2.f, 2.f}.rounded();   // edges, not the size
    CHECK(r.x == 0 && r.y == 2 && r.w == 2 && r.h == 2);
    const Rect n = RectF{-1.6f, -0.4f, 2.f, 1.f}.rounded();
    CHECK(n.x == -2 && n.y == 0 && n.w == 2 && n.h == 1);
    std::printf("ok: RectF\n");
}

static void test_basic_transforms() {
    CHECK(near(Affine2D{}.apply({3.f, 4.f}), 3.f, 4.f));
    CHECK(near(Affine2D::translate(10.f, -5.f).apply({3.f, 4.f}), 13.f, -1.f));
    CHECK(near(Affine2D::scale(2.f).apply({3.f, 4.f}), 6.f, 8.f));
    CHECK(near(Affine2D::scale(2.f, -1.f).apply({3.f, 4.f}), 6.f, -4.f));
    // Clockwise on a screen whose y axis points down.
    CHECK(near(Affine2D::rotate(90.f).apply({1.f, 0.f}), 0.f, 1.f));
    CHECK(near(Affine2D::rotate(90.f, {10.f, 10.f}).apply({10.f, 5.f}), 15.f, 10.f));
    CHECK(near(Affine2D::rotate(37.f, {10.f, 20.f}).apply({10.f, 20.f}), 10.f, 20.f));
    CHECK(near(Affine2D::scale(3.f, {10.f, 20.f}).apply({10.f, 20.f}), 10.f, 20.f));
    CHECK(near(Affine2D::scale(3.f, {10.f, 20.f}).apply({11.f, 20.f}), 13.f, 20.f));
    std::printf("ok: translate / scale / rotate\n");
}

static void test_composition() {
    const Affine2D view = Affine2D::translate(100.f, 50.f) * Affine2D::scale(2.f);
    CHECK(near(view.apply({1.f, 1.f}), 102.f, 52.f));   // scaled first, then moved
    const Affine2D other = Affine2D::scale(2.f) * Affine2D::translate(100.f, 50.f);
    CHECK(near(other.apply({1.f, 1.f}), 202.f, 102.f));
    const Affine2D all = view * Affine2D::rotate(30.f, {3.f, 4.f});
    const Point p = Affine2D::rotate(30.f, {3.f, 4.f}).apply({7.f, -2.f});
    const Point q = view.apply(p);
    CHECK(near(all.apply({7.f, -2.f}), q.x, q.y));
    CHECK(near((view * view) * all, view * (view * all)));
    std::printf("ok: composition applies the right side first\n");
}

static void test_inverse() {
    const Affine2D m = Affine2D::translate(40.f, -3.f) * Affine2D::rotate(25.f) *
                       Affine2D::scale(3.f, 0.5f);
    CHECK(near(m * m.inverse(), Affine2D{}));
    CHECK(near(m.inverse() * m, Affine2D{}));
    const Point p = m.apply({12.f, 34.f});
    CHECK(near(m.inverse().apply(p), 12.f, 34.f));
    CHECK(Affine2D::scale(0.f).inverse() == Affine2D{});   // cannot be undone
    std::printf("ok: inverse\n");
}

// The content under the mouse stays there while zooming.
static void test_zoom_at_point() {
    Affine2D view = Affine2D::translate(12.f, 7.f) * Affine2D::scale(1.5f);
    const Point mouse{200.f, 90.f};
    const Point content = view.inverse().apply(mouse);
    for (int i = 0; i < 10; ++i) view = Affine2D::scale(1.1f, mouse) * view;
    const Point now = view.apply(content);
    CHECK(std::abs(now.x - mouse.x) < 0.05f && std::abs(now.y - mouse.y) < 0.05f);
    CHECK(near(view.scaleFactor(), 1.5f * std::pow(1.1f, 10.f)));
    std::printf("ok: zooming at a point\n");
}

static void test_bounds_and_scale() {
    CHECK(near(Affine2D::scale(2.f).bounds({1, 2, 3, 4}), 2.f, 4.f, 6.f, 8.f));
    CHECK(near(Affine2D::rotate(90.f).bounds({0, 0, 10, 4}), -4.f, 0.f, 4.f, 10.f));
    CHECK(near(Affine2D::scale(-1.f, 1.f).bounds({0, 0, 10, 4}), -10.f, 0.f, 10.f, 4.f));
    CHECK(near(Affine2D::scale(2.f, 8.f).scaleFactor(), 4.f));
    CHECK(near((Affine2D::rotate(70.f) * Affine2D::scale(3.f)).scaleFactor(), 3.f));
    CHECK(near(Affine2D::scale(-2.f).scaleFactor(), 2.f));
    std::printf("ok: bounds and scaleFactor\n");
}

// Canvas keeps the stack; a backend only sees the combined transform change.
struct StackCanvas : Canvas {
    int changes = 0;
    Rect last;

    void beginFrame() override { resetTransform(); }
    void endFrame() override {}
    Size measureText(std::string_view, const Font&) override { return {}; }
    void pushClip(const Rect& r) override { last = r; }
    void popClip() override {}
    void fillRect(const Rect& r, Color) override { last = r; }
    void fillRoundedRect(const Rect& r, float, Color) override { last = r; }
    void strokeRoundedRect(const Rect& r, float, float, Color) override { last = r; }
    void drawText(std::string_view, const Font&, Color, int x, int y) override {
        last = {x, y, 0, 0};
    }

protected:
    void transformChanged() override { ++changes; }
};

static void test_canvas_stack() {
    StackCanvas impl;
    Canvas& cv = impl;
    cv.beginFrame();
    impl.changes = 0;
    cv.popTransform();   // nothing pushed: ignored
    CHECK(impl.changes == 0);
    cv.pushTransform(Affine2D::translate(100.f, 50.f));
    cv.pushTransform(Affine2D::scale(2.f));
    CHECK(near(cv.transform().apply({1.f, 1.f}), 102.f, 52.f));
    cv.popTransform();
    CHECK(cv.transform() == Affine2D::translate(100.f, 50.f));
    CHECK(impl.changes == 3);
    cv.beginFrame();   // left pushed: gone in the next frame
    CHECK(cv.transform() == Affine2D{});
    cv.popTransform();
    CHECK(cv.transform() == Affine2D{});
    std::printf("ok: Canvas transform stack\n");
}

// A canvas that only knows whole DIPs draws at the nearest ones.
static void test_fractional_fallback() {
    StackCanvas impl;
    Canvas& cv = impl;
    auto is = [&impl](int x, int y, int w, int h) {
        return impl.last.x == x && impl.last.y == y && impl.last.w == w && impl.last.h == h;
    };
    const RectF r{0.6f, 1.4f, 3.f, 3.f};
    cv.fillRect(r, Colors::white);
    CHECK(is(1, 1, 3, 3));
    cv.drawText("x", Font{}, Colors::white, Point{2.6f, 3.2f});
    CHECK(is(3, 3, 0, 0));
    cv.fillRoundedRect(r, 1.f, Colors::white);
    CHECK(is(1, 1, 3, 3));
    cv.strokeRoundedRect(RectF{5, 5, 1.4f, 1.6f}, 1.f, 1.f, Colors::white);
    CHECK(is(5, 5, 1, 2));
    cv.pushClip(r);
    CHECK(is(1, 1, 3, 3));
    std::printf("ok: fractional calls fall back to whole DIPs\n");
}

} // namespace

int main() {
    test_rectf();
    test_basic_transforms();
    test_composition();
    test_inverse();
    test_zoom_at_point();
    test_bounds_and_scale();
    test_canvas_stack();
    test_fractional_fallback();
    std::printf("Geometry tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
