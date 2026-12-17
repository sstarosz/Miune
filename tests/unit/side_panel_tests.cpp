// Miune — tests for SidePanel.

#include <cstdio>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/side_panel.hpp"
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

// Content that fills the rest of a 600 x 300 window, and a panel at its side.
struct PanelScene {
    State<bool> open = mutableStateOf(false);
    State<int> clicks = mutableStateOf(0);
    Scene s;

    explicit PanelScene(SidePanelOptions o, bool startOpen = false)
        : s(elementRoot([open = open, clicks = clicks, o]() -> Element {
                return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                           Box(Modifier{}.key("content").weight(1).fillMaxHeight()),
                           SidePanel(open, o, [clicks] {
                               return Button("Apply", [clicks] { clicks = clicks.get() + 1; });
                           }));
            }),
            600,
            300) {
        if (startOpen) {
            open = true;
            s.frame();
        }
    }
    int contentW() { return s.node("content")->bounds.w; }
    void clickBar() {
        s.click(600 - 10, 150);
        s.frame();
    }
};

void test_bar_opens_and_closes() {
    PanelScene p({.title = "Settings"});
    CHECK(!p.open.get());
    CHECK(p.contentW() == 600 - detail::kSidePanelBar);
    CHECK(p.s.canvas.findText("Settings")); // on the bar
    CHECK(!p.s.canvas.findText("Apply"));
    p.clickBar();
    CHECK(p.open.get());
    CHECK(p.s.canvas.findText("Apply"));
    p.clickBar();
    CHECK(!p.open.get());
    CHECK(!p.s.canvas.findText("Apply"));
    std::printf("ok: a click on the bar opens and closes the panel\n");
}

void test_docked() {
    PanelScene p({.title = "Settings", .width = 200}, true);
    CHECK(p.contentW() == 600 - detail::kSidePanelBar - 200);
    p.s.clickText("Apply");
    p.s.frame();
    CHECK(p.clicks.get() == 1);
    CHECK(p.open.get());
    std::printf("ok: docked, the content is narrower and the panel takes clicks\n");
}

void test_overlay() {
    PanelScene p({.title = "Settings", .width = 200, .mode = SidePanelMode::Overlay}, true);
    CHECK(p.contentW() == 600 - detail::kSidePanelBar);
    p.s.clickText("Apply");
    p.s.frame();
    CHECK(p.clicks.get() == 1 && p.open.get());
    p.s.click(100, 150); // on the scrim, over the content
    p.s.frame();
    CHECK(!p.open.get());
    p.open = true;
    p.s.frame();
    p.s.composer.handleKeyDown(Key::Escape);
    p.s.frame();
    CHECK(!p.open.get());
    std::printf("ok: over the content, a click beside it or Escape closes it\n");
}

void test_left_edge() {
    State<bool> open = mutableStateOf(true);
    Scene s(elementRoot([open]() -> Element {
                return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                           SidePanel(open,
                                     {.title = "Layers", .width = 150, .edge = Edge::Left},
                                     [] { return Text("Layer 1"); }),
                           Box(Modifier{}.key("content").weight(1).fillMaxHeight()));
            }),
            600,
            300);
    CHECK(s.node("content")->bounds.x == detail::kSidePanelBar + 150);
    const auto* layer = s.canvas.findText("Layer 1");
    CHECK(layer && layer->rect.x > detail::kSidePanelBar);
    s.click(10, 150); // the bar, at the left edge
    s.frame();
    CHECK(!open.get());
    std::printf("ok: at the left edge, the bar is on the left\n");
}

void test_controlled() {
    bool told = false;
    Scene s(elementRoot([&told]() -> Element {
                return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                           Box(Modifier{}.weight(1)),
                           SidePanel(
                               false,
                               [&told](bool v) { told = v; },
                               {.title = "Settings"},
                               [] { return Text("Inside"); }));
            }),
            600,
            300);
    s.click(590, 150);
    s.frame();
    CHECK(told);
    CHECK(!s.canvas.findText("Inside")); // shows only what it is given
    std::printf("ok: a controlled panel calls back\n");
}

} // namespace

int main() {
    test_bar_opens_and_closes();
    test_docked();
    test_overlay();
    test_left_edge();
    test_controlled();
    std::printf("SidePanel tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
