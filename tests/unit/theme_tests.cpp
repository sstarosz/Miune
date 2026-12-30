// Miune — tests for WithTheme: what it takes, and the window behind the content.

#include <cstdio>
#include <functional>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/state.hpp"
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

Element Greeting() {
    return Text("Hello");
}
Element GreetingTo(std::string name) {
    return Text("Hello " + name);
}

// WithTheme takes what is built while its theme is active.
static_assert(detail::BuiltLater<decltype(Greeting)&>);
static_assert(detail::BuiltLater<decltype([] { return Text("Hello"); })>);
static_assert(detail::BuiltLater<std::function<Element()>>);
static_assert(detail::BuiltLater<decltype(Section(Greeting))>);
static_assert(detail::BuiltLater<decltype(Section(GreetingTo, std::string("you")))>);
static_assert(!detail::BuiltLater<Element>);
static_assert(!detail::BuiltLater<decltype(Text("Hello"))>);
static_assert(!detail::BuiltLater<decltype(Column(Greeting))>);
static_assert(!detail::BuiltLater<const char*>);

void test_section_fits_everywhere() {
    const bool shown = true;
    Scene scene(elementRoot(Section([shown] {
                    return Column(Section(Greeting),
                                  shown ? Section(GreetingTo, std::string("you"))
                                        : Element::none());
                })),
                200,
                100);
    CHECK(scene.canvas.findText("Hello"));
    CHECK(scene.canvas.findText("Hello you"));
    std::printf("ok: a Section is an element like any other\n");
}

void test_text_takes_the_theme() {
    Scene scene(elementRoot([] {
                    return Column(Greeting,
                                  WithTheme(Theme::Dark(), Section(GreetingTo, std::string("you"))));
                }),
                200,
                100);
    CHECK(scene.canvas.findText("Hello")->color == Theme::Light().text);
    CHECK(scene.canvas.findText("Hello you")->color == Theme::Dark().text);
    std::printf("ok: a section takes the colors of the theme around it\n");
}

void test_window_background() {
    const State<bool> dark{false};
    Scene scene(elementRoot([dark] {
                    return WithTheme(dark ? Theme::Dark() : Theme::Light(), Greeting);
                }),
                200,
                100);
    CHECK(scene.composer.background() == Theme::Light().background);

    Rect damage;
    (void)scene.composer.takeDirtyRegion(damage);
    dark.set(true);
    scene.composer.update();
    CHECK(scene.composer.background() == Theme::Dark().background);
    CHECK(!scene.composer.takeDirtyRegion(damage)); // everything is drawn again
    std::printf("ok: the window takes the background of the theme around the app\n");
}

void test_window_background_of_a_part() {
    Scene part(elementRoot([] { return Column(WithTheme(Theme::Dark(), Greeting)); }), 200, 100);
    CHECK(part.composer.background() == Theme::Light().background);

    Theme glass = Theme::Dark();
    glass.background = glass.background.withAlpha(100);
    Scene translucent(elementRoot([glass] { return WithTheme(glass, Greeting); }), 200, 100);
    CHECK(translucent.composer.background() == Theme::Dark().background);
    std::printf("ok: a theme for a part leaves the window alone, and it is never see-through\n");
}

} // namespace

int main() {
    test_section_fits_everywhere();
    test_text_takes_the_theme();
    test_window_background();
    test_window_background_of_a_part();
    std::printf("Theme tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
