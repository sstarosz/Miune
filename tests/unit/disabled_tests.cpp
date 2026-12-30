// Miune — tests for disabled elements: no input reaches them or what lies under them.

#include <cstdio>
#include <functional>

#include "miune/core/checkbox.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/state.hpp"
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

void nothing() {}

// One element on a card that can be clicked: what got the clicks?
struct Clicks {
    int element = 0;
    int card = 0;
};

using MakeElement = std::function<Element(bool enabled, Modifier m)>;

Clicks clicksOn(const MakeElement& make, bool enabled, bool byKeyboard) {
    Clicks clicks;
    Scene scene(elementRoot([&]() -> Element {
                    return Column(
                        Modifier{}.padding(20).clickable([&clicks] { ++clicks.card; }),
                        make(enabled,
                             Modifier{}.key("element").clickable([&clicks] { ++clicks.element; })));
                }),
                300,
                100);
    const Rect bounds = scene.node("element")->bounds;
    if (byKeyboard) {
        scene.composer.handleKeyDown(Key::Tab); // the card
        scene.composer.handleKeyDown(Key::Tab); // the element, or the card again
        scene.composer.handleKeyDown(Key::Enter);
    } else {
        scene.click(bounds.x + bounds.w / 2, bounds.y + bounds.h / 2);
    }
    scene.frame();
    CHECK(scene.errors.empty());
    return clicks;
}

void test_disabled(const char* name, const MakeElement& make) {
    const Clicks mouse = clicksOn(make, false, false);
    CHECK(mouse.element == 0);
    CHECK(mouse.card == 0);
    const Clicks keyboard = clicksOn(make, false, true);
    CHECK(keyboard.element == 0);
    CHECK(keyboard.card == 1); // Tab passes the element, so the card has the focus
    CHECK(clicksOn(make, true, false).card == 0);
    std::printf("ok: a disabled %s takes no input\n", name);
}

// A click beside a disabled element is still the card's.
void test_card_still_clicks() {
    int card = 0;
    Scene scene(elementRoot([&card]() -> Element {
                    return Column(Modifier{}.padding(20).clickable([&card] { ++card; }),
                                  Button("Save", nothing, {.enabled = false}));
                }),
                300,
                100);
    scene.click(5, 5);
    CHECK(card == 1);
    std::printf("ok: the card around a disabled button can be clicked\n");
}

// A save that starts while the button is held: the release is no click any more.
void test_disabled_while_held() {
    int clicks = 0;
    const State<bool> enabled{true};
    Scene scene(elementRoot([enabled, &clicks]() -> Element {
                    return Button("Save", nothing, {.enabled = enabled.value()},
                                  Modifier{}.key("save").clickable([&clicks] { ++clicks; }));
                }),
                300,
                100);
    const Rect bounds = scene.node("save")->bounds;
    scene.composer.handleMouseDown(bounds.x + 5, bounds.y + 5);
    enabled.set(false);
    scene.frame();
    scene.composer.handleMouseUp(bounds.x + 5, bounds.y + 5);
    CHECK(clicks == 0);
    std::printf("ok: a button disabled while it is held is not clicked\n");
}

void test_cursor() {
    Scene scene(elementRoot([]() -> Element {
                    return Column(Modifier{}.padding(20).clickable(nothing).cursor(Cursor::Hand),
                                  Button("Save", nothing, {.enabled = false},
                                         Modifier{}.key("save").cursor(Cursor::Hand)));
                }),
                300,
                100);
    const Rect bounds = scene.node("save")->bounds;
    scene.composer.handleMouseMove(5, 5);
    CHECK(scene.composer.cursor() == Cursor::Hand);
    scene.composer.handleMouseMove(bounds.x + 5, bounds.y + 5);
    CHECK(scene.composer.cursor() == Cursor::Default);
    std::printf("ok: a disabled element shows no hand\n");
}

void test_two_clicks_in_a_frame() {
    const State<bool> on{false};
    Scene scene(elementRoot([on]() -> Element {
                    return Checkbox(on, "Grid", Modifier{}.key("grid"));
                }),
                300,
                100);
    const Rect bounds = scene.node("grid")->bounds;
    scene.click(bounds.x + 5, bounds.y + 5);
    CHECK(on.value());
    scene.click(bounds.x + 5, bounds.y + 5);
    CHECK(!on.value());
    std::printf("ok: two clicks on a checkbox in one frame count as two\n");
}

} // namespace

int main() {
    const State<bool> on{false};
    const State<float> volume{0.5f};
    test_disabled("button", [](bool enabled, Modifier m) {
        return Button("Save", {}, {.enabled = enabled}, std::move(m));
    });
    test_disabled("checkbox", [on](bool enabled, Modifier m) {
        return Checkbox(on, "Grid", {.enabled = enabled}, std::move(m));
    });
    test_disabled("switch", [on](bool enabled, Modifier m) {
        return Switch(on, {.enabled = enabled}, std::move(m));
    });
    test_disabled("slider", [volume](bool enabled, Modifier m) {
        return Slider(volume, {.enabled = enabled}, std::move(m));
    });
    test_card_still_clicks();
    test_disabled_while_held();
    test_cursor();
    test_two_clicks_in_a_frame();
    std::printf("Disabled tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
