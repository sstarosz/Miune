// Miune — tests for Switch.

#include <concepts>
#include <cstddef>
#include <cstdio>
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

// A switch that nothing flips does not compile.
template <typename... Arguments>
concept MakesSwitch = requires(Arguments... arguments) {
    { Switch(arguments...) } -> std::same_as<Element>;
};
static_assert(MakesSwitch<State<bool>>);
static_assert(MakesSwitch<State<bool>, SwitchOptions, Modifier>);
static_assert(MakesSwitch<State<bool>, Modifier>);
static_assert(!MakesSwitch<State<bool>, Modifier, SwitchOptions>);
static_assert(MakesSwitch<bool, void (*)(bool)>);
static_assert(MakesSwitch<bool, void (*)(bool), Modifier>);
static_assert(MakesSwitch<bool, void (*)(bool), SwitchOptions, Modifier>);
static_assert(!MakesSwitch<bool>);
static_assert(!MakesSwitch<bool, std::nullptr_t>);
static_assert(!MakesSwitch<bool, Modifier>);

void clickMiddle(Scene& scene, const char* key) {
    const Rect bounds = scene.node(key)->bounds;
    scene.click(bounds.x + bounds.w / 2, bounds.y + bounds.h / 2);
    scene.frame();
}

void test_flips_its_state() {
    const State<bool> dark{false};
    Scene scene(elementRoot([dark]() -> Element {
                    return Column(Switch(dark, Modifier{}.key("switch")));
                }),
                300,
                100);
    clickMiddle(scene, "switch");
    CHECK(dark.value());
    clickMiddle(scene, "switch");
    CHECK(!dark.value());
    scene.composer.handleKeyDown(Key::Tab);
    scene.composer.handleKeyDown(Key::Space);
    scene.frame();
    CHECK(dark.value());
    std::printf("ok: a click, or Space, flips the state\n");
}

void test_shows_its_state() {
    const State<bool> dark{false};
    Scene scene(elementRoot([dark]() -> Element {
                    return Column(Switch(dark, Modifier{}.key("switch")));
                }),
                300,
                100);
    const auto on = [&scene] { return static_cast<const SwitchNode*>(scene.node("switch"))->on; };
    CHECK(!on());
    dark.set(true);
    scene.frame();
    CHECK(on());
    std::printf("ok: a change of the state moves the switch\n");
}

void test_disabled() {
    const State<bool> dark{true};
    Scene scene(elementRoot([dark]() -> Element {
                    return Column(Switch(dark, {.enabled = false}, Modifier{}.key("switch")));
                }),
                300,
                100);
    clickMiddle(scene, "switch");
    CHECK(dark.value());
    scene.composer.handleKeyDown(Key::Tab);
    CHECK(scene.composer.focusedNode() == nullptr);
    CHECK(!scene.canvas.calls.empty());
    for (const auto& call : scene.canvas.calls) {
        CHECK(call.color.a < 255);
    }
    std::printf("ok: a disabled switch is dimmed and takes no input\n");
}

void test_value_kept_elsewhere() {
    std::vector<bool> told;
    Scene scene(elementRoot([&told]() -> Element {
                    return Column(Switch(false,
                                         [&told](bool on) { told.push_back(on); },
                                         Modifier{}.key("switch")));
                }),
                300,
                100);
    clickMiddle(scene, "switch");
    clickMiddle(scene, "switch");
    CHECK((told == std::vector<bool>{true, true})); // shows only what it is given
    std::printf("ok: a switch on a value kept elsewhere calls back\n");
}

// Two clicks before the next frame flip it twice.
void test_two_clicks_in_a_frame() {
    const State<bool> dark{false};
    Scene scene(elementRoot([dark]() -> Element {
                    return Column(Switch(dark, Modifier{}.key("switch")));
                }),
                300,
                100);
    const Rect bounds = scene.node("switch")->bounds;
    scene.click(bounds.x + 5, bounds.y + 5);
    scene.click(bounds.x + 5, bounds.y + 5);
    CHECK(!dark.value());
    std::printf("ok: two clicks in one frame flip twice\n");
}

void test_disabled_ignores_a_clickable() {
    int clicks = 0;
    const State<bool> dark{false};
    Scene scene(elementRoot([dark, &clicks]() -> Element {
                    return Column(Switch(dark, {.enabled = false},
                                         Modifier{}.key("switch").clickable([&clicks] { ++clicks; })));
                }),
                300,
                100);
    clickMiddle(scene, "switch");
    CHECK(clicks == 0);
    std::printf("ok: a disabled switch ignores the clickable of its Modifier\n");
}

} // namespace

int main() {
    test_flips_its_state();
    test_shows_its_state();
    test_disabled();
    test_value_kept_elsewhere();
    test_two_clicks_in_a_frame();
    test_disabled_ignores_a_clickable();
    std::printf("Switch tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
