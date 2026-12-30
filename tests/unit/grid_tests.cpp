// Miune — tests for Grid: items in rows that wrap.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/grid.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::Scene;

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

const Node* keyed(const Scene& s, const std::string& key) {
    for (const Node* n : s.nodes())
        if (n->key == key) return n;
    return nullptr;
}

// Cells of the given heights, keyed "c0", "c1", ...
Element cells(const std::vector<int>& heights) {
    return For(static_cast<int>(heights.size()), [heights](int i) {
        return Spacer(Modifier{}
                          .height(heights[static_cast<std::size_t>(i)])
                          .key("c" + std::to_string(i)));
    });
}

// 5 cells of at least 200 in 650: 3 columns of 208, 12 apart, in 2 rows.
void test_columns_that_fit() {
    Scene s(elementRoot([]() -> Element {
                return Grid({.minCellWidth = 200, .spacing = 12},
                            Modifier{}.width(650).key("grid"),
                            cells({40, 60, 50, 30, 30}));
            }),
            800,
            600);
    const Node* c0 = keyed(s, "c0");
    const Node* c2 = keyed(s, "c2");
    const Node* c3 = keyed(s, "c3");
    const Node* c4 = keyed(s, "c4");
    const Node* grid = keyed(s, "grid");
    CHECK(c0 && c0->bounds.x == 0 && c0->bounds.y == 0 && c0->bounds.w == 208);
    CHECK(c2 && c2->bounds.x == 440 && c2->bounds.w == 208);
    // The second row starts below the tallest cell of the first (60) and the gap.
    CHECK(c3 && c3->bounds.x == 0 && c3->bounds.y == 72);
    CHECK(c4 && c4->bounds.x == 220 && c4->bounds.y == 72);
    CHECK(grid && grid->bounds.w == 650 && grid->bounds.h == 60 + 12 + 30);
    std::printf("ok: as many columns as fit, sharing the width\n");
}

// A narrower window: fewer columns; never fewer than one.
void test_wraps_with_the_width() {
    State<int> width = State(650);
    Scene s(elementRoot([width]() -> Element {
                return Grid({.minCellWidth = 200, .spacing = 12},
                            Modifier{}.width(width.value()),
                            cells({10, 10, 10}));
            }),
            800,
            600);
    CHECK(keyed(s, "c2")->bounds.y == 0);
    width = 420; // two columns of 204
    s.frame();
    CHECK(keyed(s, "c1")->bounds.x == 216 && keyed(s, "c1")->bounds.w == 204);
    CHECK(keyed(s, "c2")->bounds.x == 0 && keyed(s, "c2")->bounds.y == 22);
    width = 150; // narrower than one cell: one column as wide as the grid
    s.frame();
    CHECK(keyed(s, "c0")->bounds.w == 150 && keyed(s, "c1")->bounds.y == 22);
    std::printf("ok: the rows wrap as the width changes\n");
}

// In a ScrollColumn it fills the width and scrolls down.
void test_in_a_scroll_column() {
    Scene s(elementRoot([]() -> Element {
                return ScrollColumn(
                    Modifier{}.fillMaxWidth().height(100),
                    Grid({.minCellWidth = 100, .spacing = 0}, cells({80, 80, 80, 80, 80})));
            }),
            300 + detail::kScrollbarRoom,
            200);
    // 300 wide beside the scrollbar: 3 columns of 100; 2 rows of 80, taller than the 100 of the view.
    CHECK(keyed(s, "c2")->bounds.x == 200 && keyed(s, "c2")->bounds.w == 100);
    CHECK(keyed(s, "c4")->bounds.y == 80);
    std::printf("ok: a grid in a scroll column\n");
}

// The variadic form, and no items at all.
void test_forms() {
    Scene s(elementRoot([]() -> Element {
                return Column(Grid({.minCellWidth = 50}, Text("a"), Text("b")),
                              Grid({}, cells({})));
            }),
            200,
            100);
    CHECK(s.canvas.findText("a") && s.canvas.findText("b"));
    CHECK(s.errors.empty());
    std::printf("ok: items as arguments, and an empty grid\n");
}

} // namespace

int main() {
    test_columns_that_fit();
    test_wraps_with_the_width();
    test_in_a_scroll_column();
    test_forms();
    std::printf("Grid tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
