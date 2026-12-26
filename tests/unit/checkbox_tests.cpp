// Miune — tests for Checkbox.

#include <cstdio>
#include <vector>

#include "miune/core/checkbox.hpp"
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

void test_click_box_or_label() {
    State<bool> show = mutableStateOf(false);
    Scene s(elementRoot([show]() -> Element {
                return Column(Checkbox(show, "Show model", {}, Modifier{}.key("box")));
            }),
            300,
            100);
    const Rect b = s.node("box")->bounds;
    s.click(b.x + 5, b.y + b.h / 2); // the box
    s.frame();
    CHECK(show.value());
    s.clickText("Show model"); // the label
    s.frame();
    CHECK(!show.value());
    s.composer.handleKeyDown(Key::Tab);
    s.composer.handleKeyDown(Key::Space);
    s.frame();
    CHECK(show.value());
    std::printf("ok: a click on the box or the label, or Space, toggles it\n");
}

void test_looks() {
    State<bool> show = mutableStateOf(true);
    Scene s(elementRoot([show]() -> Element { return Checkbox(show, "Show model"); }), 300, 100);
    const auto lines = [&s] {
        int n = 0;
        for (const auto& c : s.canvas.calls) n += c.kind == test::DrawCall::Kind::Line;
        return n;
    };
    CHECK(lines() == 1); // the check mark
    show = false;
    s.frame();
    CHECK(lines() == 0);
    std::printf("ok: a check mark only while checked\n");
}

void test_disabled() {
    State<bool> show = mutableStateOf(false);
    Scene s(elementRoot(
                [show]() -> Element { return Checkbox(show, "Show model", {.enabled = false}); }),
            300,
            100);
    s.clickText("Show model");
    s.frame();
    CHECK(!show.value());
    const auto* text = s.canvas.findText("Show model");
    CHECK(text && text->color.a < 255);
    std::printf("ok: a disabled checkbox is dimmed and takes no clicks\n");
}

void test_controlled() {
    std::vector<bool> told;
    Scene s(elementRoot([&told]() -> Element {
                return Checkbox(false, "Run 2", [&told](bool on) { told.push_back(on); });
            }),
            300,
            100);
    s.clickText("Run 2");
    s.frame();
    s.clickText("Run 2");
    s.frame();
    CHECK((told == std::vector<bool>{true, true})); // shows only what it is given
    std::printf("ok: a controlled checkbox calls back\n");
}

} // namespace

int main() {
    test_click_box_or_label();
    test_looks();
    test_disabled();
    test_controlled();
    std::printf("Checkbox tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
