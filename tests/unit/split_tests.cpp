// Miune — tests for SplitRow and SplitColumn.

#include <array>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/split.hpp"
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

constexpr int kStrip = detail::kDividerSize;

// ---- at compile time -------------------------------------------------------

constexpr std::array<int, 2> fitted(std::array<int, 2> sizes, int room, int restMin) {
    const std::array<PaneOptions, 2> limits{{{.min = 50, .max = 200}, {.min = 30}}};
    detail::fitPanes(sizes, limits, room, restMin);
    return sizes;
}
static_assert(fitted({100, 100}, 500, 40) == std::array{100, 100});
static_assert(fitted({10, 900}, 1000, 40) == std::array{50, 900});  // the minimum
static_assert(fitted({300, 100}, 500, 40) == std::array{200, 100}); // the maximum
static_assert(fitted({100, 100}, 200, 40) == std::array{100, 60});  // the last gives way first
static_assert(fitted({100, 100}, 130, 40) == std::array{60, 30});
static_assert(fitted({100, 100}, 60, 40) == std::array{50, 10}); // below the minimum
static_assert(fitted({100, 100}, 0, 40) == std::array{0, 0});

using Section = Element (*)();
static_assert(AnyPane<decltype(Pane(std::declval<State<int>>(), std::declval<Section>()))>);
static_assert(detail::restPaneCount<SizedPane, RestPane> == 1);
static_assert(detail::restPaneCount<SizedPane, SizedPane> == 0);
static_assert(!detail::PaneContent<int>);
template <class Limits>
concept RestTakes = requires(Limits limits, Section content) { Pane(limits, content); };
static_assert(RestTakes<RestOptions>);
static_assert(!RestTakes<PaneOptions>); // a pane without a size has no maximum
static_assert(!RestTakes<int>);        // a size is a State, or a drag would be lost

// ---- scenes ----------------------------------------------------------------

Element Filled(const char* key) { return Box(Modifier{}.key(key).fillMaxWidth().fillMaxHeight()); }

void drag(Scene& scene, Point from, std::vector<Point> path) {
    scene.composer.handleMouseMove(static_cast<int>(from.x), static_cast<int>(from.y));
    scene.composer.handleMouseDown(static_cast<int>(from.x), static_cast<int>(from.y));
    for (const Point& to : path) {
        scene.composer.handleMouseMove(static_cast<int>(to.x), static_cast<int>(to.y));
        scene.frame();
    }
    const Point end = path.empty() ? from : path.back();
    scene.composer.handleMouseUp(static_cast<int>(end.x), static_cast<int>(end.y));
    scene.frame();
}

// A list, the content and details, in 609 x 300.
struct ThreePanes {
    State<int> listWidth = State<int>(150);
    State<int> detailsWidth = State<int>(100);
    Scene scene;

    ThreePanes()
        : scene(elementRoot([list = listWidth, details = detailsWidth] {
                    return SplitRow(
                        Pane(list, {.min = 80, .max = 300}, [] { return Filled("list"); }),
                        Pane({.min = 200}, [] { return Filled("content"); }),
                        Pane(details, [] { return Filled("details"); }));
                }),
                600 + kStrip,
                300) {}
    Rect at(const char* key) { return scene.node(key)->bounds; }
};

void test_layout() {
    ThreePanes three;
    CHECK(three.at("list").x == 0 && three.at("list").w == 150);
    CHECK(three.at("content").x == 150 + kStrip);
    CHECK(three.at("content").w == 600 - kStrip - 150 - 100);
    CHECK(three.at("details").w == 100 && three.at("details").right() == 600 + kStrip);
    CHECK(three.at("details").h == 300);
    std::printf("ok: the pane without a size takes the rest\n");
}

void test_drag() {
    ThreePanes three;
    drag(three.scene, {154, 100}, {{170, 100}, {194, 250}});
    CHECK(three.listWidth.value() == 190);
    CHECK(three.at("list").w == 190 && three.at("details").w == 100);

    // The one after the rest grows as its divider goes left.
    const int edge = three.at("details").x;
    drag(three.scene, {static_cast<float>(edge - 4), 10}, {{static_cast<float>(edge - 34), 10}});
    CHECK(three.detailsWidth.value() == 130);
    CHECK(three.at("list").w == 190);

    // A press alone moves nothing.
    drag(three.scene, {191, 100}, {});
    CHECK(three.listWidth.value() == 190);
    std::printf("ok: a drag sizes the pane at that side\n");
}

void test_limits() {
    ThreePanes three;
    drag(three.scene, {154, 100}, {{5, 100}});
    CHECK(three.listWidth.value() == 80);
    drag(three.scene, {84, 100}, {{600, 100}});
    CHECK(three.at("content").w == 200); // its minimum comes before the list's maximum
    CHECK(three.at("list").w == 600 - kStrip - 200 - 100);
    three.detailsWidth = 40;
    three.scene.frame();
    drag(three.scene, {static_cast<float>(three.at("list").right() + 4), 100}, {{600, 100}});
    CHECK(three.listWidth.value() == 300);

    // Back from past the end, the divider waits for the pointer.
    drag(three.scene, {304, 100}, {{500, 100}, {350, 100}});
    CHECK(three.listWidth.value() == 300);
    drag(three.scene, {304, 100}, {{500, 100}, {294, 100}});
    CHECK(three.listWidth.value() == 290);
    std::printf("ok: a drag stops at the limits\n");
}

void test_small_window() {
    ThreePanes three;
    three.scene.composer.setViewport(350, 300);
    three.scene.frame();
    CHECK(three.at("list").w == 350 - 2 * kStrip - 200 - 40);
    CHECK(three.at("details").w == 40 && three.at("content").w == 200);
    CHECK(three.listWidth.value() == 150 && three.detailsWidth.value() == 100);
    three.scene.composer.setViewport(10, 300);
    three.scene.frame();
    CHECK(three.at("list").w == 0 && three.at("content").w == 0);
    three.scene.composer.setViewport(600 + kStrip, 300);
    three.scene.frame();
    CHECK(three.at("list").w == 150 && three.at("details").w == 100);
    std::printf("ok: a small window squeezes the panes and keeps their sizes\n");
}

void test_keyboard() {
    ThreePanes three;
    Composer& composer = three.scene.composer;
    composer.handleKeyDown(Key::Tab);
    composer.handleKeyDown(Key::Right);
    composer.handleKeyDown(Key::Right); // no frame in between
    three.scene.frame();
    CHECK(three.at("list").w == 150 + 2 * detail::kDividerKeyStep);
    composer.handleKeyDown(Key::Home);
    three.scene.frame();
    CHECK(three.listWidth.value() == 80);
    CHECK(!composer.handleKeyDown(Key::Up));
    composer.handleKeyDown(Key::Tab);
    composer.handleKeyDown(Key::Right); // away from the pane on its right
    CHECK(three.detailsWidth.value() == 100 - detail::kDividerKeyStep);
    composer.handleKeyDown(Key::End);
    CHECK(three.detailsWidth.value() == 40);
    std::printf("ok: the arrow keys, Home and End move the divider\n");
}

bool lit(const Scene& scene) {
    for (const test::DrawCall& call : scene.canvas.calls) {
        if (call.kind == test::DrawCall::Kind::FillRoundedRect &&
            call.color == currentTheme().primary) {
            return true;
        }
    }
    return false;
}

void test_look() {
    ThreePanes three;
    Composer& composer = three.scene.composer;
    CHECK(!lit(three.scene));
    composer.handleMouseMove(154, 100);
    three.scene.frame();
    CHECK(lit(three.scene));
    CHECK(composer.cursor() == Cursor::ResizeHorizontal);
    composer.handleMouseDown(154, 100);
    composer.handleMouseMove(20, 100); // past the end: still held
    three.scene.frame();
    CHECK(lit(three.scene));
    CHECK(composer.cursor() == Cursor::ResizeHorizontal);
    composer.handleMouseUp(20, 100);
    composer.handleMouseMove(300, 100);
    three.scene.frame();
    CHECK(!lit(three.scene)); // a click leaves no mark
    composer.handleKeyDown(Key::Right);
    three.scene.frame();
    CHECK(lit(three.scene));
    std::printf("ok: the divider lights up while it is in use\n");
}

void test_column_and_nesting() {
    auto listWidth = State<int>(100);
    auto logHeight = State<int>(60);
    Scene scene(elementRoot([listWidth, logHeight] {
                    return SplitRow(
                        Pane(listWidth, [] { return Filled("list"); }),
                        Pane(SplitColumn(Pane([] { return Filled("editor"); }),
                                         Pane(logHeight, [] { return Filled("log"); }))));
                }),
                400,
                300);
    CHECK(scene.node("log")->bounds.y == 240 && scene.node("log")->bounds.x == 100 + kStrip);
    CHECK(scene.node("editor")->bounds.h == 300 - 60 - kStrip);
    scene.composer.handleMouseMove(200, 236);
    CHECK(scene.composer.cursor() == Cursor::ResizeVertical);
    drag(scene, {200, 236}, {{200, 196}});
    CHECK(logHeight.value() == 100 && listWidth.value() == 100);
    CHECK(scene.node("log")->bounds.h == 100);
    std::printf("ok: a column in a row\n");
}

void test_a_drag_keeps_the_panes() {
    auto width = State<int>(100);
    int built = 0;
    Scene scene(elementRoot([width, &built] {
                    return SplitRow(Pane(width,
                                         [&built] {
                                             ++built;
                                             auto clicks = watch(0);
                                             return Button(std::to_string(clicks.value()),
                                                           [clicks] { clicks = clicks + 1; });
                                         }),
                                    Pane([] { return Filled("content"); }));
                }),
                400,
                300);
    scene.clickText("0");
    scene.frame();
    CHECK(scene.canvas.findText("1"));
    CHECK(built == 2);
    Rect damage;
    while (scene.composer.takeDirtyRegion(damage)) {
    }
    scene.composer.handleMouseMove(104, 200);
    scene.composer.handleMouseDown(104, 200);
    scene.composer.handleMouseMove(154, 200);
    scene.frame();
    CHECK(scene.composer.takeDirtyRegion(damage));
    CHECK(damage.x == 0 && damage.right() == 400); // both panes are drawn again
    scene.composer.handleMouseUp(154, 200);
    scene.frame();
    CHECK(width.value() == 150);
    CHECK(built == 2);
    CHECK(scene.canvas.findText("1"));
    std::printf("ok: a drag does not build the panes again\n");
}

void test_content_is_cut_off() {
    auto width = State<int>(60);
    int clicks = 0;
    Scene scene(elementRoot([width, &clicks] {
                    return SplitRow(Pane(width,
                                         [&clicks] {
                                             return Box(Modifier{}.size(200, 50).clickable(
                                                 [&clicks] { ++clicks; }));
                                         }),
                                    Pane([] { return Filled("content"); }));
                }),
                400,
                300);
    scene.click(30, 20);
    CHECK(clicks == 1);
    scene.click(120, 20);
    CHECK(clicks == 1);
    CHECK(scene.canvas.clipsBalanced());
    std::printf("ok: content does not reach into the next pane\n");
}

void test_without_a_limit() {
    auto height = State<int>(70);
    Scene scene(elementRoot([height] {
                    return ScrollColumn(
                        Modifier{}.fillMaxWidth().fillMaxHeight(),
                        SplitColumn(Pane(height, [] { return Filled("top"); }),
                                    Pane(Box(Modifier{}.key("bottom").size(50, 400)))));
                }),
                300,
                200);
    CHECK(scene.node("top")->bounds.h == 70);
    CHECK(scene.node("bottom")->bounds.y == 70 + kStrip && scene.node("bottom")->bounds.h == 400);
    drag(scene, {100, 74}, {{100, 94}});
    CHECK(scene.node("top")->bounds.h == 90);
    CHECK(scene.node("bottom")->bounds.h == 400);
    scene.composer.handleKeyDown(Key::End); // there is none
    CHECK(height.value() == 90);
    std::printf("ok: in a ScrollColumn the rest is as tall as its content\n");
}

void test_hidden_panes() {
    const auto listShown = State<bool>(true);
    const auto logShown = State<bool>(true);
    const auto listWidth = State<int>(100);
    const auto logWidth = State<int>(80);
    int clicks = 0;
    Scene scene(elementRoot([=, &clicks] {
                    return SplitRow(
                        Pane(listWidth, {.shown = listShown}, [] { return Filled("list"); }),
                        Pane([&clicks] {
                            const auto typed = watch(0);
                            return Button("editor " + std::to_string(typed.value()),
                                          [typed, &clicks] {
                                              typed = typed + 1;
                                              ++clicks;
                                          },
                                          Modifier{}.key("editor").fillMaxWidth());
                        }),
                        Pane(logWidth, {.shown = logShown}, [] { return Filled("log"); }));
                }),
                400,
                300);
    scene.clickText("editor 0");
    scene.frame();
    CHECK(scene.node("editor")->bounds.w == 400 - 100 - 80 - 2 * kStrip);

    // Its room and its divider go to the rest, which keeps what it holds.
    logShown.set(false);
    scene.frame();
    CHECK(!scene.node("log"));
    CHECK(scene.node("editor")->bounds.right() == 400);
    CHECK(scene.canvas.findText("editor 1"));
    listShown.set(false);
    scene.frame();
    CHECK(scene.node("editor")->bounds.x == 0 && scene.node("editor")->bounds.w == 400);
    CHECK(scene.canvas.findText("editor 1"));
    CHECK(scene.canvas.of(test::DrawCall::Kind::FillRect).empty()); // no lines
    // Tab does not stop at the dividers.
    scene.composer.handleKeyDown(Key::Tab);
    scene.composer.handleKeyDown(Key::Tab);
    scene.composer.handleKeyDown(Key::Enter);
    CHECK(clicks == 2);

    // Back with the sizes from before, and the dividers work.
    listShown.set(true);
    logShown.set(true);
    scene.frame();
    CHECK(scene.node("list")->bounds.w == 100 && scene.node("log")->bounds.w == 80);
    CHECK(listWidth.value() == 100 && logWidth.value() == 80);
    drag(scene, {104, 100}, {{124, 100}});
    CHECK(scene.node("list")->bounds.w == 120);
    CHECK(scene.errors.empty() && scene.canvas.clipsBalanced());
    std::printf("ok: a hidden pane gives its room to the rest\n");
}

} // namespace

int main() {
    test_layout();
    test_drag();
    test_limits();
    test_small_window();
    test_keyboard();
    test_look();
    test_column_and_nesting();
    test_a_drag_keeps_the_panes();
    test_content_is_cut_off();
    test_without_a_limit();
    test_hidden_panes();
    std::printf("Split tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
