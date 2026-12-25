// Miune — tests for the spacing between the children of a Row or a Column.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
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

Element Cell(const std::string& key) { return Spacer(Modifier{}.size(20, 10).key(key)); }

bool isAt(const Scene& scene, const std::string& key, const Rect& expected) {
    const Node* node = keyed(scene, key);
    return node && node->bounds.x == expected.x && node->bounds.y == expected.y &&
           node->bounds.w == expected.w && node->bounds.h == expected.h;
}

void test_column() {
    Scene scene(elementRoot([]() -> Element {
                    return Column({.spacing = 8},
                                  Modifier{}.padding(5).key("column"),
                                  Cell("first"),
                                  Cell("second"),
                                  Cell("third"));
                }),
                400,
                300);
    CHECK(isAt(scene, "first", {5, 5, 20, 10}));
    CHECK(isAt(scene, "second", {5, 23, 20, 10}));
    CHECK(isAt(scene, "third", {5, 41, 20, 10}));
    // Between the children only: nothing before the first or after the last.
    CHECK(isAt(scene, "column", {0, 0, 30, 5 + 3 * 10 + 2 * 8 + 5}));
    std::printf("ok: the children of a Column are the spacing apart\n");
}

void test_row() {
    Scene scene(elementRoot([]() -> Element {
                    return Row({.spacing = 8},
                               Modifier{}.padding(5).key("row"),
                               Cell("first"),
                               Cell("second"),
                               Cell("third"));
                }),
                400,
                300);
    CHECK(isAt(scene, "first", {5, 5, 20, 10}));
    CHECK(isAt(scene, "second", {33, 5, 20, 10}));
    CHECK(isAt(scene, "third", {61, 5, 20, 10}));
    CHECK(isAt(scene, "row", {0, 0, 5 + 3 * 20 + 2 * 8 + 5, 20}));
    std::printf("ok: the children of a Row are the spacing apart\n");
}

// Weighted children share what the others and the spacing leave.
void test_weighted_children() {
    Scene scene(elementRoot([]() -> Element {
                    return Column(
                        {.spacing = 10},
                        Modifier{}.fillMaxHeight(),
                        Row({.spacing = 10},
                            Modifier{}.width(200),
                            Spacer(Modifier{}.height(10).weight(1).key("one")),
                            Cell("fixed"),
                            Spacer(Modifier{}.height(10).weight(3).key("three"))),
                        Spacer(Modifier{}.width(20).weight(1).key("rest")),
                        Cell("bottom"));
                }),
                400,
                300);
    // 200 less the fixed child (20) and two gaps (20): 160, in 1 to 3.
    CHECK(isAt(scene, "one", {0, 0, 40, 10}));
    CHECK(isAt(scene, "fixed", {50, 0, 20, 10}));
    CHECK(isAt(scene, "three", {80, 0, 120, 10}));
    CHECK(isAt(scene, "rest", {0, 20, 20, 260}));
    CHECK(isAt(scene, "bottom", {0, 290, 20, 10}));
    std::printf("ok: weighted children share the room between the gaps\n");
}

void test_fill_the_rest() {
    Scene scene(elementRoot([]() -> Element {
                    return Row({.spacing = 10},
                               Modifier{}.width(200),
                               Cell("label"),
                               Spacer(Modifier{}.height(10).fillMaxWidth().key("rest")));
                }),
                400,
                300);
    CHECK(isAt(scene, "rest", {30, 0, 170, 10}));
    std::printf("ok: a child that fills the rest starts after the gap\n");
}

// A child that shows nothing leaves no gap, also when it comes and goes.
void test_hidden_child() {
    const State<bool> shown = State(false);
    Scene scene(elementRoot([shown]() -> Element {
                    return Column({.spacing = 8},
                                  Cell("first"),
                                  If(shown.value(), Cell("hidden")),
                                  [] { return Element::none(); },
                                  Cell("last"));
                }),
                400,
                300);
    CHECK(isAt(scene, "last", {0, 18, 20, 10}));
    shown = true;
    scene.frame();
    CHECK(isAt(scene, "hidden", {0, 18, 20, 10}));
    CHECK(isAt(scene, "last", {0, 36, 20, 10}));
    shown = false;
    scene.frame();
    CHECK(isAt(scene, "last", {0, 18, 20, 10}));
    std::printf("ok: a child that shows nothing leaves no gap\n");
}

void test_spacing_changes() {
    const State<int> spacing = State(4);
    Scene scene(elementRoot([spacing]() -> Element {
                    return Column({.spacing = spacing.value()}, Cell("first"), Cell("second"));
                }),
                400,
                300);
    CHECK(isAt(scene, "second", {0, 14, 20, 10}));
    spacing = 30;
    scene.frame();
    CHECK(isAt(scene, "second", {0, 40, 20, 10}));
    spacing = -5; // never over each other
    scene.frame();
    CHECK(isAt(scene, "second", {0, 10, 20, 10}));
    std::printf("ok: the spacing follows its value\n");
}

// Options kept in a variable, and children from a loop.
void test_forms() {
    Scene scene(elementRoot([]() -> Element {
                    const StackOptions options{.spacing = 8};
                    const auto cell = [](int i) { return Cell("cell" + std::to_string(i)); };
                    return Column(options, Row(options, For(2, cell)), Cell("below"));
                }),
                400,
                300);
    CHECK(isAt(scene, "cell1", {28, 0, 20, 10}));
    CHECK(isAt(scene, "below", {0, 18, 20, 10}));
    CHECK(scene.errors.empty());
    std::printf("ok: options in a variable, children from a loop\n");
}

} // namespace

int main() {
    test_column();
    test_row();
    test_weighted_children();
    test_fill_the_rest();
    test_hidden_child();
    test_spacing_changes();
    test_forms();
    std::printf("Spacing tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
