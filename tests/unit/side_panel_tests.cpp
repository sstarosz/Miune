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

// Frames until the panel has finished sliding.
void settle(Scene& s) {
    for (int i = 0; i < 4; ++i) s.advance(detail::kSidePanelSlideMs);
}

// Content that fills the rest of a 600 x 300 window, and a panel at its side.
struct PanelScene {
    State<bool> open = State(false);
    State<int> clicks = State(0);
    Scene s;

    explicit PanelScene(SidePanelOptions o, bool startOpen = false)
        : s(elementRoot([open = open, clicks = clicks, o]() -> Element {
                return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                           Box(Modifier{}.key("content").weight(1).fillMaxHeight()),
                           SidePanel(open, o, [clicks] {
                               return Button("Apply", [clicks] { clicks = clicks.value() + 1; });
                           }));
            }),
            600,
            300) {
        if (startOpen) {
            open = true;
            settle(s);
        }
    }
    int contentW() { return s.node("content")->bounds.w; }
    void clickBar() {
        s.click(600 - 10, 150);
        settle(s);
    }
};

void test_bar_opens_and_closes() {
    PanelScene p({.title = "Settings"});
    CHECK(!p.open.value());
    CHECK(p.contentW() == 600 - detail::kSidePanelBar);
    CHECK(p.s.canvas.findText("Settings")); // on the bar
    CHECK(!p.s.canvas.findText("Apply"));
    p.s.composer.handleMouseMove(600 - 10, 150);
    CHECK(p.s.composer.cursor() == Cursor::Default); // the arrow, as over a button
    p.clickBar();
    CHECK(p.open.value());
    CHECK(p.s.canvas.findText("Apply"));
    p.clickBar();
    CHECK(!p.open.value());
    CHECK(!p.s.canvas.findText("Apply"));
    std::printf("ok: a click on the bar opens and closes the panel\n");
}

void test_docked() {
    PanelScene p({.title = "Settings", .width = 200}, true);
    CHECK(p.contentW() == 600 - detail::kSidePanelBar - 200);
    p.s.clickText("Apply");
    settle(p.s);
    CHECK(p.clicks.value() == 1);
    CHECK(p.open.value());
    std::printf("ok: docked, the content is narrower and the panel takes clicks\n");
}

void test_overlay() {
    PanelScene p({.title = "Settings", .width = 200, .mode = SidePanelMode::Overlay}, true);
    CHECK(p.contentW() == 600 - detail::kSidePanelBar);
    p.s.clickText("Apply");
    settle(p.s);
    CHECK(p.clicks.value() == 1 && p.open.value());
    p.s.click(100, 150); // on the scrim, over the content
    settle(p.s);
    CHECK(!p.open.value());
    p.open = true;
    settle(p.s);
    p.s.composer.handleKeyDown(Key::Escape);
    settle(p.s);
    CHECK(!p.open.value());
    std::printf("ok: over the content, a click beside it or Escape closes it\n");
}

void test_left_edge() {
    State<bool> open = State(true);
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
    settle(s);
    CHECK(!open.value());
    std::printf("ok: at the left edge, the bar is on the left\n");
}

// A text field in the content, and two in the panel.
struct FormScene {
    State<bool> open = State(false);
    State<std::string> query = State(std::string("q"));
    State<std::string> first = State(std::string("a"));
    State<std::string> second = State(std::string("b"));
    Scene s;

    explicit FormScene(SidePanelMode mode)
        : s(elementRoot(
                [open = open, query = query, first = first, second = second, mode]() -> Element {
                    return Row(
                        Modifier{}.fillMaxWidth().fillMaxHeight(),
                        Column(Modifier{}.weight(1).fillMaxHeight(),
                               TextField(query, Modifier{}.key("query").width(100))),
                        SidePanel(open,
                                  {.title = "Settings", .width = 200, .mode = mode},
                                  [first, second] {
                                      return Column(
                                          TextField(first, Modifier{}.key("first").width(100)),
                                          TextField(second, Modifier{}.key("second").width(100)));
                                  }));
                }),
            600,
            300) {}
    bool focused(const char* key) {
        const Node* n = s.node(key);
        return n && s.composer.focusedNode() == n;
    }
};

void test_focus_moves_in_and_back() {
    FormScene f(SidePanelMode::Docked);
    f.s.click(590, 150); // the bar
    settle(f.s);
    CHECK(f.open.value());
    CHECK(f.focused("first"));
    f.s.composer.handleKeyDown(Key::Tab);
    CHECK(f.focused("second"));
    f.open = false; // closed by the app, with the focus inside
    settle(f.s);
    const Node* focused = f.s.composer.focusedNode();
    CHECK(focused && focused->bounds.x > 500); // the bar
    // Closed while the focus is elsewhere: it stays there.
    f.open = true;
    settle(f.s);
    f.s.clickText("q");
    settle(f.s);
    CHECK(f.focused("query"));
    f.open = false;
    settle(f.s);
    CHECK(f.focused("query"));
    std::printf("ok: the focus moves into the panel as it opens, and back to the bar\n");
}

void test_overlay_keeps_tab() {
    FormScene f(SidePanelMode::Overlay);
    f.open = true;
    settle(f.s);
    bool content = false;
    for (int i = 0; i < 6; ++i) {
        f.s.composer.handleKeyDown(Key::Tab);
        content = content || f.focused("query");
    }
    CHECK(!content);
    f.open = false;
    settle(f.s);
    f.s.composer.clearFocus();
    for (int i = 0; i < 3; ++i) {
        f.s.composer.handleKeyDown(Key::Tab);
        content = content || f.focused("query");
    }
    CHECK(content); // closed, the content is in the Tab order again
    std::printf("ok: over the content, Tab stays in the panel\n");
}

void test_slide() {
    PanelScene p({.title = "Settings", .width = 200});
    const int closed = p.contentW();
    p.open = true;
    p.s.advance(0); // the slide starts
    p.s.advance(0);
    CHECK(p.contentW() == closed); // nothing out yet
    p.s.advance(detail::kSidePanelSlideMs / 2);
    const int half = p.contentW();
    CHECK(half < closed && half > closed - 200); // part of the way
    // A click on the part still in the bar does not reach the panel.
    const auto* apply = p.s.canvas.findText("Apply");
    CHECK(!apply || apply->rect.x < 600);
    settle(p.s);
    CHECK(p.contentW() == closed - 200);
    p.open = false;
    p.s.advance(0);
    p.s.advance(0);
    p.s.advance(detail::kSidePanelSlideMs / 2);
    CHECK(p.contentW() > closed - 200 && p.contentW() < closed);
    CHECK(p.s.canvas.findText("Apply")); // still sliding in
    settle(p.s);
    CHECK(p.contentW() == closed);
    CHECK(!p.s.canvas.findText("Apply"));
    std::printf("ok: the panel slides out and back in\n");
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
    settle(s);
    CHECK(told);
    CHECK(!s.canvas.findText("Inside")); // shows only what it is given
    std::printf("ok: a controlled panel calls back\n");
}

Element Units(const std::string& name, State<int> clicks) {
    return Button(name + " " + std::to_string(clicks), [clicks] { ++clicks; });
}

// The content gets its own copy of what follows it, in each form of the panel.
void test_content_with_arguments() {
    const State<bool> open(true);
    const State<int> clicks(0);
    Scene s(elementRoot([open, clicks]() -> Element {
                std::string name = "knots";   // gone when the content is built
                return Row(
                    SidePanel(open, {.title = "A", .width = 200}, Units, name, clicks),
                    SidePanel(
                        true, [](bool) {}, {.title = "B", .width = 200}, Units, "metres", clicks));
            }),
            600,
            300);
    CHECK(s.clickText("knots 0"));
    s.frame();
    CHECK(s.canvas.findText("knots 1"));
    CHECK(s.canvas.findText("metres 1"));
    CHECK(s.errors.empty());
    std::printf("ok: a panel passes arguments to its content\n");
}

} // namespace

int main() {
    test_bar_opens_and_closes();
    test_docked();
    test_overlay();
    test_left_edge();
    test_focus_moves_in_and_back();
    test_overlay_keeps_tab();
    test_slide();
    test_controlled();
    test_content_with_arguments();
    std::printf("SidePanel tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
