// Miune — tests for NumberField.

#include <cstdio>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/number_field.hpp"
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

void clearField(Scene& s) {
    s.composer.handleKeyDown(Key::A, Mods::Ctrl);
    s.composer.handleKeyDown(Key::Backspace);
}

// A rate field of 1..10 next to a button, to move the focus away.
struct RateScene {
    State<double> rate = mutableStateOf(4.0);
    Scene s{elementRoot([rate = rate]() -> Element {
                return Column(NumberField(rate, {.unit = "°/s", .min = 1, .max = 10, .step = 0.5}),
                              Button("other", Modifier{}.clickable([] {})));
            }),
            400,
            300};
};

void test_typing_writes() {
    RateScene r;
    CHECK(r.s.canvas.findText("4") && r.s.canvas.findText("°/s"));
    r.s.composer.handleKeyDown(Key::Tab);
    clearField(r.s);
    r.s.composer.handleText("7");
    r.s.composer.handleText(".");
    r.s.composer.handleText("5");
    r.s.frame();
    CHECK(r.rate.value() == 7.5);
    CHECK(!r.s.canvas.findText("Between 1 and 10"));
    std::printf("ok: a number in the range is written as it is typed\n");
}

void test_out_of_range() {
    RateScene r;
    r.s.composer.handleKeyDown(Key::Tab);
    clearField(r.s);
    r.s.composer.handleText("12");
    r.s.frame();
    CHECK(r.rate.value() == 4.0); // not written
    CHECK(r.s.canvas.findText("Between 1 and 10"));
    // The error line does not take the focus from the field.
    r.s.composer.handleText("x");
    r.s.frame();
    CHECK(r.s.canvas.findText("12x"));
    clearField(r.s);
    r.s.composer.handleText("x");
    r.s.frame();
    CHECK(r.rate.value() == 4.0);
    CHECK(r.s.canvas.findText("Between 1 and 10"));
    // The focus moves on: the field shows the value again, and no error.
    r.s.composer.handleKeyDown(Key::Tab);
    r.s.frame();
    CHECK(!r.s.canvas.findText("Between 1 and 10"));
    CHECK(r.s.canvas.findText("4") && !r.s.canvas.findText("x"));
    std::printf("ok: a number outside the range is shown as an error and not written\n");
}

void test_arrow_steps() {
    RateScene r;
    r.s.composer.handleKeyDown(Key::Tab);
    r.s.composer.handleKeyDown(Key::Up);
    CHECK(r.rate.value() == 4.5);
    r.s.composer.handleKeyDown(Key::Down);
    r.s.composer.handleKeyDown(Key::Down);
    CHECK(r.rate.value() == 3.5);
    for (int i = 0; i < 30; ++i) r.s.composer.handleKeyDown(Key::Up);
    CHECK(r.rate.value() == 10.0); // within the range
    r.s.frame();
    CHECK(r.s.canvas.findText("10"));
    std::printf("ok: Up and Down step within the range\n");
}

// The app keeps the value: a change calls back, and the field shows what it is
// given once it no longer has focus.
void test_controlled() {
    std::vector<double> told;
    State<double> kept = mutableStateOf(0.25);
    Scene s(elementRoot([&told, kept]() -> Element {
                return Column(NumberField(kept.value(),
                                          [&told](double v) { told.push_back(v); },
                                          {.decimals = 3}),
                              Button("other", Modifier{}.clickable([] {})));
            }),
            400,
            300);
    CHECK(s.canvas.findText("0.250"));
    s.composer.handleKeyDown(Key::Tab);
    s.composer.handleKeyDown(Key::Up);
    CHECK((told == std::vector<double>{1.25}));
    s.composer.handleKeyDown(Key::Tab); // away: shows the value it is given
    s.frame();
    CHECK(s.canvas.findText("0.250"));
    kept = 2.0;
    s.frame();
    CHECK(s.canvas.findText("2.000"));
    std::printf("ok: a controlled field calls back and shows what it is given\n");
}

void test_parse() {
    CHECK(detail::parseNumber(" 3.5 ") == 3.5);
    CHECK(detail::parseNumber("+2") == 2.0);
    CHECK(detail::parseNumber("-1e2") == -100.0);
    CHECK(!detail::parseNumber(""));
    CHECK(!detail::parseNumber("1.5x"));
    CHECK(!detail::parseNumber("nan"));
    CHECK(detail::numberError("0", {.min = 1}) == "At least 1");
    CHECK(detail::numberError("abc", {}) == "Not a number");
    std::printf("ok: what reads as a number\n");
}

} // namespace

int main() {
    test_typing_writes();
    test_out_of_range();
    test_arrow_steps();
    test_controlled();
    test_parse();
    std::printf("NumberField tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
