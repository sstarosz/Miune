// Miune — tests for Modifier::hoverBackground and Modifier::onHover.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::DrawCall;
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

const Color kMark = Color{200, 0, 0, 40};

bool drawsMark(const Scene& s) {
    for (const DrawCall& c : s.canvas.calls)
        if (c.kind == DrawCall::Kind::FillRect && c.color == kMark) return true;
    return false;
}

// Two rows of 100x20, one below the other; only the first has a hover look.
void test_hover_background() {
    Scene s(elementRoot([]() -> Element {
        return Column(Row(Modifier{}.size(100, 20).hoverBackground(kMark), Text("a")),
                      Row(Modifier{}.size(100, 20), Text("b")));
    }));
    CHECK(!drawsMark(s));
    s.composer.handleMouseMove(50, 10);
    CHECK(s.frame());
    CHECK(drawsMark(s));
    // Over the text inside the row: still over the row.
    s.composer.handleMouseMove(3, 5);
    s.frame();
    CHECK(drawsMark(s));
    s.composer.handleMouseMove(50, 30); // the second row
    CHECK(s.frame());
    CHECK(!drawsMark(s));
    s.composer.handleMouseMove(50, 10);
    s.frame();
    s.composer.handleMouseLeave();
    CHECK(s.frame());
    CHECK(!drawsMark(s));
    std::printf("ok: a hover background shows only while the pointer is over it\n");
}

// onHover tells the app; a row keeps it while the pointer is over a button in it.
void test_on_hover() {
    std::vector<bool> told;
    State<std::string> marked = mutableStateOf(std::string());
    Scene s(elementRoot([&told, marked]() -> Element {
        return Column(
            Row(Modifier{}.size(200, 30).onHover([&told, marked](bool over) {
                    told.push_back(over);
                    marked = over ? std::string("first") : std::string();
                }),
                Button("Go", Modifier{}.size(60, 30).clickable([] {}))),
            Text(marked.value().empty() ? "none" : marked.value()));
    }));
    s.composer.handleMouseMove(100, 15);
    s.frame();
    CHECK((told == std::vector<bool>{true}));
    CHECK(s.canvas.findText("first") != nullptr);
    s.composer.handleMouseMove(30, 15); // over the button in the row
    s.frame();
    CHECK((told == std::vector<bool>{true}));
    s.composer.handleMouseMove(100, 100); // below
    s.frame();
    CHECK((told == std::vector<bool>{true, false}));
    CHECK(s.canvas.findText("none") != nullptr);
    std::printf("ok: onHover is told when the pointer comes and goes\n");
}

// Content that moves under a still pointer: told after the frame.
void test_content_moves() {
    std::vector<bool> told;
    State<int> top = mutableStateOf(0);
    Scene s(elementRoot([&told, top]() -> Element {
        return Column(Spacer(Modifier{}.size(10, top.value())),
                      Row(Modifier{}.size(100, 20).onHover([&told](bool over) {
                          told.push_back(over);
                      })));
    }));
    s.composer.handleMouseMove(50, 10);
    CHECK((told == std::vector<bool>{true}));
    top = 50; // the row moves away from the pointer
    s.frame();
    s.frame(); // the call is posted while the tree updates
    CHECK((told == std::vector<bool>{true, false}));
    std::printf("ok: content moving under the pointer is told too\n");
}

} // namespace

int main() {
    test_hover_background();
    test_on_hover();
    test_content_moves();
    std::printf("Hover tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
