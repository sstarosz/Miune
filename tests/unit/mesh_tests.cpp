// Miune — tests for Mesh: polygons with holes and islands become triangles that
// cover exactly the same area.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <random>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/mesh.hpp"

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

using Ring = std::vector<Point>;
using Rings = std::vector<Ring>;

double signedArea(const Ring& r) {
    double sum = 0.0;
    for (std::size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        sum += static_cast<double>(r[j].x) * r[i].y - static_cast<double>(r[i].x) * r[j].y;
    return sum / 2.0;
}
double area(const Ring& r) { return std::abs(signedArea(r)); }
double area(const Mesh& m) {
    double sum = 0.0;
    for (std::size_t i = 0; i < m.indices().size(); i += 3)
        sum += area(Ring{m.vertices()[m.indices()[i]], m.vertices()[m.indices()[i + 1]],
                         m.vertices()[m.indices()[i + 2]]});
    return sum;
}
// The signed sum over the outline: the filled area, if it was put together right.
double outlineArea(const Mesh& m) {
    double sum = 0.0;
    for (const Ring& r : m.outline()) sum += signedArea(r);
    return std::abs(sum);
}
bool close(double a, double b) { return std::abs(a - b) <= 1e-4 * std::max(1.0, std::abs(b)); }

bool filled(const Mesh& m, Point p) {
    for (std::size_t i = 0; i < m.indices().size(); i += 3) {
        const Ring t{m.vertices()[m.indices()[i]], m.vertices()[m.indices()[i + 1]],
                     m.vertices()[m.indices()[i + 2]]};
        if (area(t) > 0.0 && detail::sideOfRing(p, t) >= 0) return true;
    }
    return false;
}

Ring square(float x, float y, float size) {
    return {{x, y}, {x + size, y}, {x + size, y + size}, {x, y + size}};
}
// A star-shaped ring around (cx, cy): never crosses itself, bends a lot.
Ring blob(std::mt19937& rng, float cx, float cy, float rMin, float rMax, int n) {
    std::uniform_real_distribution<float> radius(rMin, rMax);
    Ring r;
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        const float d = radius(rng);
        r.push_back({cx + std::cos(a) * d, cy + std::sin(a) * d});
    }
    return r;
}

static void test_simple_shapes() {
    const Mesh tri = Mesh::polygon({{0, 0}, {10, 0}, {0, 10}});
    CHECK(tri.indices().size() == 3 && close(area(tri), 50.0));
    const Mesh sq = Mesh::polygon(square(1, 2, 10));
    CHECK(sq.indices().size() == 6 && close(area(sq), 100.0));
    CHECK(sq.bounds().x == 1.f && sq.bounds().y == 2.f && sq.bounds().w == 10.f);

    // An L and a C, in both directions, closed or not.
    for (Ring r : {Ring{{0, 0}, {20, 0}, {20, 5}, {5, 5}, {5, 20}, {0, 20}},
                   Ring{{0, 0}, {20, 0}, {20, 5}, {5, 5}, {5, 15}, {20, 15}, {20, 20}, {0, 20}}}) {
        const double want = area(r);
        CHECK(close(area(Mesh::polygon(r)), want));
        CHECK(!filled(Mesh::polygon(r), {12.f, 10.f}));
        std::reverse(r.begin(), r.end());
        CHECK(close(area(Mesh::polygon(r)), want));
        r.push_back(r.front());
        CHECK(close(area(Mesh::polygon(r)), want));
    }
    std::printf("ok: simple polygons\n");
}

static void test_holes_and_islands() {
    // Land with a lake, an island in the lake, and a second land; mixed order.
    const Rings rings{square(40, 40, 10), square(200, 0, 50), square(0, 0, 100),
                      square(20, 20, 60)};
    const Mesh m = Mesh::polygons(rings);
    CHECK(close(area(m), 10000.0 - 3600.0 + 100.0 + 2500.0));
    CHECK(filled(m, {10, 50}) && !filled(m, {30, 30}) && filled(m, {45, 45}));
    CHECK(filled(m, {225, 25}) && !filled(m, {150, 25}));

    // Holes that touch the ring and each other.
    const Mesh touching = Mesh::polygons({square(0, 0, 30), square(0, 10, 10), square(10, 10, 10)});
    CHECK(close(area(touching), 900.0 - 200.0));
    CHECK(Mesh::polygons({square(0, 0, 10), square(0, 0, 10)}).empty() ||
          close(area(Mesh::polygons({square(0, 0, 10), square(0, 0, 10)})), 0.0));
    std::printf("ok: holes and islands\n");
}

static void test_random_shapes() {
    std::mt19937 rng(7);
    int bad = 0;
    for (int round = 0; round < 400; ++round) {
        const int n = 3 + round % 120;
        Rings rings{blob(rng, 0, 0, 60, 100, n)};
        double want = area(rings[0]);
        if (n > 8) {   // rings of > 8 points contain the circle of radius 50
            for (int k = 0; k < round % 5; ++k) {
                const float a = 1.2566f * static_cast<float>(k);
                rings.push_back(blob(rng, 30 * std::cos(a), 30 * std::sin(a), 4, 15, 3 + k * 5));
                want -= area(rings.back());
                rings.push_back(blob(rng, 30 * std::cos(a), 30 * std::sin(a), 0.5f, 1.f, 5));
                if (3 + k * 5 < 8) {
                    rings.pop_back();   // might reach out of a hole with few corners
                } else {
                    want += area(rings.back());
                }
            }
        }
        std::shuffle(rings.begin(), rings.end(), rng);
        const Mesh m = Mesh::polygons(rings);
        if (!close(area(m), want) || !close(outlineArea(m), want)) ++bad;
    }
    CHECK(bad == 0);
    std::printf("ok: 400 random shapes, %d wrong\n", bad);
}

static void test_large_polygon() {
    std::mt19937 rng(1);
    Rings rings{blob(rng, 0, 0, 9000, 10000, 20000)};
    for (int y = -10; y <= 10; ++y)
        for (int x = -10; x <= 10; ++x)
            rings.push_back(blob(rng, x * 500.f, y * 500.f, 50, 200, 40));
    double want = area(rings[0]);
    for (std::size_t i = 1; i < rings.size(); ++i) want -= area(rings[i]);
    const Mesh m = Mesh::polygons(rings);   // a quadratic algorithm would hang here
    CHECK(close(area(m), want));
    std::printf("ok: 20000 points with 441 holes: %zu triangles\n",
                m.indices().size() / 3);
}

static void test_bad_input() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(Mesh{}.empty() && Mesh{}.vertices().empty() && Mesh{}.outline().empty());
    CHECK(Mesh::polygon({}).empty());
    CHECK(Mesh::polygon({{0, 0}, {1, 1}}).empty());
    CHECK(Mesh::polygon({{0, 0}, {5, 5}, {10, 10}, {3, 3}}).empty());   // a line
    CHECK(Mesh::polygon({{2, 2}, {2, 2}, {2, 2}, {2, 2}}).empty());
    CHECK(Mesh::polygon({{0, 0}, {nan, 0}, {0, 10}}).empty());
    CHECK(close(area(Mesh::polygons({{{0, nan}, {1, 0}, {1, 1}}, square(0, 0, 10)})), 100.0));

    // Crossing itself: some triangles, but no hang, crash or bad index.
    const Mesh bow = Mesh::polygon({{0, 0}, {10, 10}, {10, 0}, {0, 10}});
    for (const std::uint32_t i : bow.indices()) CHECK(i < bow.vertices().size());
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> any(0.f, 100.f);
    for (int round = 0; round < 50; ++round) {
        Ring r;
        for (int i = 0; i < 60; ++i) r.push_back({any(rng), any(rng)});
        const Mesh m = Mesh::polygon(r);
        for (const std::uint32_t i : m.indices())
            if (i >= m.vertices().size()) CHECK(false);
    }

    // Triangles naming vertices that are not there are dropped.
    const Mesh partly({{0, 0}, {1, 0}, {0, 1}}, {0, 1, 2, 0, 1, 3, 0, 1});
    CHECK(partly.indices().size() == 3);
    CHECK(Mesh({{0, 0}, {1, 0}, {0, 1}}, {0, 1, 7}).empty());
    std::printf("ok: bad input\n");
}

static void test_outline() {
    const Mesh hole = Mesh::polygons({square(0, 0, 30), square(10, 10, 10)});
    const Rings rings = hole.outline();
    CHECK(rings.size() == 2);
    CHECK(close(outlineArea(hole), 800.0));
    // Triangles in mixed directions, and one that shares no vertex.
    const Mesh mixed({{0, 0}, {10, 0}, {10, 10}, {0, 10}, {20, 0}, {30, 0}, {20, 10}},
                     {0, 1, 2, 0, 3, 2, 4, 5, 6});
    CHECK(mixed.outline().size() == 2);
    CHECK(close(outlineArea(mixed), 150.0));
    std::printf("ok: outline\n");
}

static void test_identity() {
    const Mesh a = Mesh::polygon(square(0, 0, 10));
    const Mesh b = Mesh::polygon(square(0, 0, 10));
    std::weak_ptr<const void> life;
    {
        const Mesh c = a;
        CHECK(c == a && c.id() == a.id() && !(a == b) && a.id() != b.id());
        CHECK(&c.vertices() == &a.vertices());   // shared, not copied
        const Mesh d = Mesh::polygon(square(0, 0, 5));
        life = d.lifetime();
        CHECK(!life.expired());
    }
    CHECK(life.expired());
    CHECK(a.lifetime().lock() != nullptr);
    std::printf("ok: copies share, backends can tell when a mesh is gone\n");
}

} // namespace

int main() {
    test_simple_shapes();
    test_holes_and_islands();
    test_random_shapes();
    test_large_polygon();
    test_bad_input();
    test_outline();
    test_identity();
    std::printf("Mesh tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
