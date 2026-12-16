// Miune — tests for fillMaxHeight() and fillMaxWidth() inside a Column or Row.

#include <cstdio>

#include "miune/core/choice.hpp"
#include "miune/core/element.hpp"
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

// The size a DrawArea was drawn at.
struct Drawn {
    int w = -1, h = -1;
};

Element Probe(Drawn& drawn, Modifier m) {
    return DrawArea(std::move(m), [&drawn](DrawScope& d) { drawn = {d.width(), d.height()}; });
}

void test_fill_height_in_column() {
    Drawn drawn;
    Scene s(elementRoot([&]() -> Element {
                return Column(Modifier{}.fillMaxWidth().fillMaxHeight(),
                              Text("title"),
                              Probe(drawn, Modifier{}.fillMaxWidth().fillMaxHeight()));
            }),
            400,
            300);
    CHECK(drawn.w == 400 && drawn.h == 300 - 14);
    std::printf("ok: fillMaxHeight takes the rest of a Column\n");
}

void test_fill_height_with_spacing_and_after() {
    Drawn drawn;
    Scene s(elementRoot([&]() -> Element {
                return Column(Modifier{}.height(200).padding(10),
                              Text("a"),
                              Column(Modifier{}.fillMaxHeight(),
                                     Probe(drawn, Modifier{}.width(50).fillMaxHeight())));
            }),
            400,
            300);
    // 200 less the padding (20) and the Text (14), through a nested Column.
    CHECK(drawn.w == 50 && drawn.h == 166);
    std::printf("ok: the height left passes through a nested Column\n");
}

enum class Page { one, two };

void test_tabs_under_a_title() {
    Drawn drawn;
    State<Page> page = mutableStateOf(Page::one);
    Scene s(elementRoot([&]() -> Element {
                return Column(
                    Modifier{}.fillMaxWidth().fillMaxHeight(),
                    Text("title"),
                    Tabs(page,
                         Tab(Page::one,
                             "One",
                             [&] { return Probe(drawn, Modifier{}.fillMaxWidth().weight(1)); }),
                         Tab(Page::two, "Two", [] { return Text("two"); })));
            }),
            400,
            300);
    CHECK(drawn.w == 400 && drawn.h == 300 - 14 - 34);
    std::printf("ok: Tabs under a title fill the height below it\n");
}

void test_unbounded_column_unchanged() {
    Drawn drawn;
    Scene s(elementRoot([&]() -> Element {
                return ScrollColumn(
                    Modifier{}.fillMaxWidth().fillMaxHeight(),
                    Text("a"),
                    Probe(drawn, Modifier{}.fillMaxWidth().height(40).fillMaxHeight()));
            }),
            400,
            300);
    CHECK(drawn.h == 40); // nothing to fill in a scroll: its own height
    std::printf("ok: in a scrolling column a child keeps its own height\n");
}

void test_fill_width_in_row() {
    Drawn drawn;
    Scene s(elementRoot([&]() -> Element {
                return Row(Modifier{}.fillMaxWidth(),
                           Text("label"),
                           Probe(drawn, Modifier{}.fillMaxWidth().height(20)));
            }),
            400,
            300);
    CHECK(drawn.w == 400 - 35 && drawn.h == 20);
    std::printf("ok: fillMaxWidth takes the rest of a Row\n");
}

void test_overflow_unchanged() {
    // Children that size themselves still run past a Column that is too short.
    Scene s(elementRoot([]() -> Element {
                return Column(Modifier{}.fillMaxHeight(),
                              Box(Modifier{}.height(250), Text("a")),
                              Box(Modifier{}.height(100), Text("b")));
            }),
            400,
            300);
    const Node* root = s.composer.rootNode();
    CHECK(root->bounds.h == 300);
    CHECK(s.canvas.findText("b"));
    std::printf("ok: children that size themselves keep their size\n");
}

// A timeline in a ScrollColumn: rows of a fixed height, each with a line that
// fills the row's height and text that takes the rest of its width.
void test_rows_in_a_scroll_column() {
    Drawn line, text, wide;
    Scene s(elementRoot([&]() -> Element {
                return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight(),
                                    Row(Modifier{}.fillMaxWidth().height(58),
                                        Probe(line, Modifier{}.width(36).fillMaxHeight()),
                                        Probe(text, Modifier{}.weight(1).height(20))),
                                    Probe(wide, Modifier{}.fillMaxWidth().height(10)));
            }),
            400,
            300);
    CHECK(s.composer.rootNode()->bounds.w == 400);
    CHECK(line.w == 36 && line.h == 58);
    CHECK(text.w == 400 - 36 && text.h == 20);
    CHECK(wide.w == 400);
    std::printf("ok: rows in a ScrollColumn fill its width and their own height\n");
}

// Without fillMaxWidth, a ScrollColumn is as wide as its widest child.
void test_scroll_column_hugs_its_children() {
    Scene s(elementRoot([]() -> Element {
                return ScrollColumn(Modifier{}.height(100), Text("abc"));
            }),
            400,
            300);
    CHECK(s.composer.rootNode()->bounds.w == 3 * 7);
    std::printf("ok: a ScrollColumn hugs its children without fillMaxWidth\n");
}

} // namespace

int main() {
    test_fill_height_in_column();
    test_fill_height_with_spacing_and_after();
    test_tabs_under_a_title();
    test_unbounded_column_unchanged();
    test_fill_width_in_row();
    test_overflow_unchanged();
    test_rows_in_a_scroll_column();
    test_scroll_column_hugs_its_children();
    std::printf("Fill tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
