// Miune — tests for strokes: how dashes take a line apart, and arcs.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/stroke.hpp"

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
Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

const RectF kAll{-1e9f, -1e9f, 2e9f, 2e9f};

struct Run {
    std::vector<Point> pts;
    bool closed;
};
std::vector<Run> runs(const std::vector<Point>& pts, bool closed, const StrokeStyle& s,
                      const RectF& visible = kAll, float pixel = 0.f) {
    std::vector<Run> out;
    detail::strokeRuns(pts, closed, s, pixel, visible,
                       [&](const std::vector<Point>& r, bool c) { out.push_back({r, c}); });
    return out;
}

// "0,0 5,0 | 8,0 10,0 10,3", with "o" after a closed one.
std::string str(const std::vector<Run>& all) {
    std::string s;
    for (const Run& r : all) {
        if (!s.empty()) s += " | ";
        for (std::size_t i = 0; i < r.pts.size(); ++i) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%s%g,%g", i ? " " : "",
                          std::round(r.pts[i].x * 100.f) / 100.f,
                          std::round(r.pts[i].y * 100.f) / 100.f);
            s += buf;
        }
        if (r.closed) s += " o";
    }
    return s;
}

const std::vector<Point> kCorner = {{0, 0}, {10, 0}, {10, 10}};
const std::vector<Point> kSquare = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};

void test_dashes() {
    CHECK(str(runs(kCorner, false, {})) == "0,0 10,0 10,10");
    CHECK(str(runs(kCorner, false, {.dash = {4, 2}})) ==
          "0,0 4,0 | 6,0 10,0 | 10,2 10,6 | 10,8 10,10");
    // A dash around the corner, and an offset into the pattern.
    CHECK(str(runs(kCorner, false, {.dash = {4, 4}, .dashOffset = 4})) ==
          "4,0 8,0 | 10,2 10,6");
    CHECK(str(runs(kCorner, false, {.dash = {6, 3}})) == "0,0 6,0 | 9,0 10,0 10,5 | 10,8 10,10");
    CHECK(str(runs(kCorner, false, {.dash = {6, 3}, .dashOffset = -9})) ==
          str(runs(kCorner, false, {.dash = {6, 3}})));
    // An odd number of lengths: twice in a row, dashes and gaps swapped.
    CHECK(str(runs({{0, 0}, {12, 0}}, false, {.dash = {1, 2, 3}})) == "0,0 1,0 | 3,0 6,0 | 7,0 9,0");
    // No gap: a solid look in pieces. No length at all, or nonsense: solid.
    CHECK(runs(kCorner, false, {.dash = {5, 0}}).size() == 4);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (const std::vector<float>& bad :
         {std::vector<float>{0, 0}, {-1, 5}, {nan, 5}, {inf, 5}})
        CHECK(str(runs(kCorner, false, {.dash = bad})) == "0,0 10,0 10,10");
    CHECK(str(runs(kCorner, false, {.dash = {4, 2}, .dashOffset = nan})) ==
          str(runs(kCorner, false, {.dash = {4, 2}})));
    // Dashes too fine to see.
    CHECK(runs(kCorner, false, {.dash = {0.1f, 0.1f}}, kAll, 1.f).size() == 1);
}

void test_dots() {
    const auto dots = runs({{0, 0}, {10, 0}}, false, {.dash = {0, 5}, .cap = StrokeCap::Round});
    CHECK(dots.size() == 3);   // also at the very start and end
    for (std::size_t i = 0; i < dots.size(); ++i) {
        CHECK(std::abs(dots[i].pts.front().x - 5.f * static_cast<float>(i)) < 1e-3f);
        CHECK(dots[i].pts.size() == 2 && dots[i].pts[1].x > dots[i].pts[0].x &&
              dots[i].pts[1].x - dots[i].pts[0].x < 0.01f);
    }
    CHECK(runs({{0, 0}, {10, 0}}, false, {.dash = {0, 5}}).empty());   // flat ends
    // So far away that a float has no room for a direction.
    const auto afar = runs({{1e7f, 0}, {1e7f + 10, 0}}, false,
                           {.dash = {0, 5}, .cap = StrokeCap::Round});
    CHECK(afar.size() == 3 && afar[0].pts.size() == 1);
    CHECK(str(runs({{3, 4}}, false, {})) == "3,4");
    CHECK(str(runs({{3, 4}, {3, 4}, {3, 4}}, true, {.dash = {1, 1}})) == "3,4");
    CHECK(runs({}, false, {}).empty() && runs({}, true, {.dash = {1, 1}}).empty());
}

void test_rings() {
    CHECK(str(runs(kSquare, true, {})) == "0,0 10,0 10,10 0,10 o");
    CHECK(str(runs({{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}, true, {})) ==
          "0,0 10,0 10,10 0,10 o");   // the first point given again
    // The last dash goes on into the first one, around the corner.
    CHECK(str(runs(kSquare, true, {.dash = {10, 10}, .dashOffset = 5})) ==
          "10,5 10,10 5,10 | 0,5 0,0 5,0");
    // ... but not when a gap ends there. (The first one comes last.)
    CHECK(str(runs(kSquare, true, {.dash = {10, 10}})) == "10,10 0,10 | 0,0 10,0");
    // One dash that is longer than the ring.
    CHECK(str(runs(kSquare, true, {.dash = {100, 5}})) == "0,0 10,0 10,10 0,10 o");
    CHECK(runs(kSquare, true, {.dash = {5, 100}, .dashOffset = 10}).empty());
    CHECK(!runs({{0, 0}, {10, 0}}, true, {})[0].closed);   // no inside
}

void test_points_left_out() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(str(runs({{0, 0}, {0, 0}, {nan, 3}, {10, 0}, {10, 0}}, false, {})) == "0,0 10,0");
    // Closer than a tenth of a pixel; it still ends where it ends.
    std::vector<Point> fine;
    for (int i = 0; i <= 10000; ++i) fine.push_back({static_cast<float>(i) * 0.001f, 0.f});
    const auto r = runs(fine, false, {}, kAll, 1.f);
    CHECK(r.size() == 1 && r[0].pts.size() < 105 && r[0].pts.back().x == fine.back().x);
}

// Is p on one of the dashes?
bool covered(const std::vector<Run>& all, Point p) {
    for (const Run& r : all)
        for (std::size_t i = 0; i + 1 < r.pts.size() + (r.closed ? 1 : 0); ++i) {
            const Point a = r.pts[i], b = r.pts[(i + 1) % r.pts.size()];
            const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.f, 1.f);
            if (std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy) < 0.02f) return true;
        }
    return false;
}

// Leaving out what is not visible changes nothing in what is, for random lines
// and patterns.
void test_culling() {
    std::mt19937 rng{7};
    const auto random = [&](float lo, float hi) {
        return std::uniform_real_distribution<float>(lo, hi)(rng);
    };
    int wrong = 0, looked = 0;
    for (int round = 0; round < 300; ++round) {
        std::vector<Point> pts;
        const int n = 2 + round % 7;
        for (int i = 0; i < n; ++i) pts.push_back({random(-200, 300), random(-200, 300)});
        StrokeStyle s{.dash = {random(0.5f, 30), random(1, 30)}, .dashOffset = random(-50, 50)};
        if (round % 3 == 0) s.dash.insert(s.dash.end(), {random(1, 9), random(1, 9)});
        const bool closed = round % 2 == 0;
        const RectF visible{0, 0, 100, 100};
        const auto all = runs(pts, closed, s), some = runs(pts, closed, s, visible);
        for (std::size_t i = 0; i + 1 < pts.size() + (closed && n > 2 ? 1 : 0); ++i)
            for (int k = 0; k < 60; ++k) {
                const float t = random(0, 1);
                const Point a = pts[i], b = pts[(i + 1) % pts.size()];
                const Point p{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
                if (!RectF{1, 1, 98, 98}.contains(p)) continue;
                ++looked;
                // Points at the very end of a dash may go either way.
                if (covered(all, p) != covered(some, p)) ++wrong;
            }
    }
    std::printf("  culling: %d of %d points differ\n", wrong, looked);
    CHECK(looked > 3000 && wrong * 500 < looked);

    // A very long line only costs what is seen of it.
    const auto longest = runs({{-5e6f, 50}, {5e6f, 50}}, false, {.dash = {5, 5}}, {0, 0, 100, 100});
    CHECK(longest.size() >= 9 && longest.size() <= 14);
}

void test_arcs() {
    for (const float radius : {0.5f, 10.f, 500.f, 20000.f}) {
        const auto pts = detail::arcPoints({3, 4}, radius, 30.f, 200.f, 1.f);
        float worst = 0.f;
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            const Point mid{(pts[i].x + pts[i + 1].x) / 2.f, (pts[i].y + pts[i + 1].y) / 2.f};
            worst = std::max(worst, std::abs(std::hypot(mid.x - 3.f, mid.y - 4.f) - radius));
        }
        CHECK(worst < 0.11f);
        CHECK(pts.size() < 3000);
        const float a = 230.f * 3.14159265f / 180.f;
        CHECK(std::abs(pts.back().x - 3.f - radius * std::cos(a)) < 1e-3f * radius);
        CHECK(std::abs(pts.back().y - 4.f - radius * std::sin(a)) < 1e-3f * radius);
    }
}

// A canvas that knows no more than plain lines still shows all of it.
struct PlainCanvas : Canvas {
    std::vector<std::vector<Point>> lines;
    RectF ring;
    int rings = 0;
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view, const Font&) override { return {}; }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect& r, float, float, Color) override {
        ring = r;
        ++rings;
    }
    void drawText(std::string_view, const Font&, Color, int, int) override {}
    void drawPolyline(const std::vector<Point>& pts, Color, float) override {
        lines.push_back(pts);
    }
};

void test_plain_canvas() {
    PlainCanvas plain;
    Canvas& cv = plain;
    cv.drawPolyline(kCorner, Colors::text, {.dash = {4, 2}});
    CHECK(plain.lines.size() == 4 && plain.lines[0].back().x == 4.f);
    plain.lines.clear();
    cv.strokePolygon(kSquare, Colors::text, {.width = 2});
    CHECK(plain.lines.size() == 1 && plain.lines[0].size() == 5);
    plain.lines.clear();
    cv.strokeCircle({50, 50}, 20, Colors::text, {.width = 2});
    CHECK(plain.rings == 1 && plain.ring.x == 30.f && plain.ring.w == 40.f);
    cv.strokeArc({50, 50}, 20, 0, 90, Colors::text, {});
    CHECK(plain.lines.size() == 1);
    CHECK(std::abs(plain.lines[0].front().x - 70.f) < 1e-3f);   // from the right ...
    CHECK(std::abs(plain.lines[0].back().y - 70.f) < 1e-3f);    // ... to the bottom
    plain.lines.clear();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    cv.strokeCircle({50, 50}, 0, Colors::text, {});
    cv.strokeArc({50, 50}, -5, 0, 90, Colors::text, {});
    cv.strokeArc({50, 50}, nan, 0, 90, Colors::text, {});
    cv.strokeArc({50, 50}, 5, 0, 0, Colors::text, {});
    cv.pushTransform(Affine2D::scale(0.f));
    cv.strokeArc({50, 50}, 5, 0, 90, Colors::text, {});
    CHECK(plain.lines.empty() && plain.rings == 1);
}

} // namespace

int main() {
    test_dashes();
    test_dots();
    test_rings();
    test_points_left_out();
    test_culling();
    test_arcs();
    test_plain_canvas();
    std::printf("Stroke tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
