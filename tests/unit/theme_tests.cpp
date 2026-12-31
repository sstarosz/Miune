// Miune — tests for themes: what the window shows, who sees a change, and Theme::System().

#include <chrono>
#include <concepts>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "miune/core/choice.hpp"
#include "miune/core/element.hpp"
#include "miune/core/keep.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/theme.hpp"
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

// Theme::System() is a pair, so it has no colors to read or to change.
static_assert(!std::convertible_to<WindowTheme, Theme>);
static_assert(std::convertible_to<Theme, WindowTheme>);
static_assert(std::same_as<decltype(Theme::System()), WindowTheme>);

// The values of the options convert to the type of the State, but not with a loss.
static_assert(std::convertible_to<Option<Theme>, Option<WindowTheme>>);
static_assert(!std::convertible_to<Option<double>, Option<int>>);

Theme NightRed() {
    Theme theme = Theme::Dark();
    theme.background = Color::fromHex(0xFF120808);
    theme.text = Color::fromHex(0xFFF0887C);
    return theme;
}

Color colorOf(const Scene& scene, const char* text) {
    const auto* call = scene.canvas.findText(text);
    CHECK(call != nullptr);
    return call ? call->color : Colors::transparent;
}

Element Deep(State<int> ticks) {
    return Text("deep {}", ticks);
}

void test_every_section_shows_the_theme() {
    const State<int> ticks{0};
    Scene scene(elementRoot([ticks] {
        return Column(Text("top"), [ticks] { return Column(Section(Deep, ticks)); });
    }));
    CHECK(colorOf(scene, "top") == Theme::Light().text);
    CHECK(colorOf(scene, "deep 0") == Theme::Light().text);

    scene.composer.windowTheme() = NightRed();
    scene.frame();
    CHECK(colorOf(scene, "top") == NightRed().text);
    CHECK(colorOf(scene, "deep 0") == NightRed().text);

    ticks = 1; // only the deep section runs again
    scene.frame();
    CHECK(colorOf(scene, "deep 1") == NightRed().text);
    std::printf("ok: every section shows the theme of the window\n");
}

void test_window_background() {
    Scene scene(elementRoot([] { return Text("Hello", {.color = Colors::danger}); }));
    CHECK(scene.composer.background() == Theme::Light().background);

    Rect damage;
    (void)scene.composer.takeDirtyRegion(damage);
    scene.composer.windowTheme() = NightRed();
    CHECK(scene.composer.needsRepaint());
    CHECK(scene.composer.update());
    CHECK(scene.composer.background() == NightRed().background);
    CHECK(!scene.composer.takeDirtyRegion(damage)); // all of the window is drawn again

    Theme glass = Theme::Dark();
    glass.background = glass.background.withAlpha(100);
    scene.composer.windowTheme() = glass;
    CHECK(scene.composer.background() == Theme::Dark().background);
    std::printf("ok: the window has the background of its theme, never see-through\n");
}

void test_follows_the_system() {
    Scene scene(elementRoot([] { return Text("Hello"); }));
    scene.composer.setSystemIsDark(true);
    scene.frame();
    CHECK(colorOf(scene, "Hello") == Theme::Light().text); // set to light, whatever the system is

    scene.composer.windowTheme() = Theme::System();
    scene.frame();
    CHECK(colorOf(scene, "Hello") == Theme::Dark().text);

    scene.composer.setSystemIsDark(false);
    scene.frame();
    CHECK(colorOf(scene, "Hello") == Theme::Light().text);

    scene.composer.windowTheme() = Theme::System(Theme::Light(), NightRed());
    scene.composer.setSystemIsDark(true);
    scene.frame();
    CHECK(colorOf(scene, "Hello") == NightRed().text);

    scene.composer.setSystemIsDark(true); // no news
    CHECK(!scene.composer.needsRepaint());
    std::printf("ok: Theme::System() follows the system, with themes of the app too\n");
}

void test_a_dropdown_switches_the_theme() {
    Scene scene(elementRoot([] {
                    return Column(Dropdown(windowTheme(),
                                           Modifier{}.width(150),
                                           Option(Theme::System(), "As the system"),
                                           Option(Theme::Light(), "Light"),
                                           Option(NightRed(), "Night, red")),
                                  Text("Hello"));
                }),
                300,
                300);
    CHECK(scene.canvas.findText("Light"));
    CHECK(scene.clickText("Light"));
    scene.frame();
    CHECK(scene.clickText("Night, red"));
    scene.frame();
    CHECK(scene.composer.windowTheme().value() == NightRed());
    CHECK(colorOf(scene, "Hello") == NightRed().text);
    CHECK(scene.canvas.findText("Night, red"));
    std::printf("ok: windowTheme() goes into a Dropdown\n");
}

void test_a_coroutine_goes_on() {
    const State<int> ticks{0};
    Scene scene(elementRoot([ticks] {
        startSectionCoroutine([ticks]() -> SectionCoroutine {
            while (true) {
                co_await delay(50);
                ticks = ticks + 1;
            }
        });
        return Text("n={}", ticks);
    }));
    scene.advance(50);
    scene.composer.windowTheme() = NightRed();
    scene.advance(50);
    CHECK(colorOf(scene, "n=2") == NightRed().text);
    CHECK(scene.errors.empty());
    std::printf("ok: a coroutine of a section goes on when the theme changes\n");
}

void test_two_windows() {
    Scene one(elementRoot([] { return Text("Hello"); }));
    Scene two(elementRoot([] { return Text("Hello"); }));
    one.composer.windowTheme() = NightRed();
    CHECK(one.frame());
    CHECK(!two.frame());
    CHECK(colorOf(two, "Hello") == Theme::Light().text);
    std::printf("ok: each window has a theme of its own\n");
}

Element AsksInAnAction() {
    return Button("Dark", [] { windowTheme() = Theme::Dark(); });
}

void test_only_in_a_section() {
    CHECK(currentTheme() == Theme::Light());
    Scene scene(elementRoot(AsksInAnAction));
    CHECK(scene.clickText("Dark"));
    CHECK(scene.errors.size() == 1 && scene.errors[0].contains("windowTheme()"));
    std::printf("ok: windowTheme() in an action is reported\n");
}

} // namespace

int main() {
    test_every_section_shows_the_theme();
    test_window_background();
    test_follows_the_system();
    test_a_dropdown_switches_the_theme();
    test_a_coroutine_goes_on();
    test_two_windows();
    test_only_in_a_section();
    std::printf("Theme tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
