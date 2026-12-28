// Miune - tests for the rules of a section, in the order that the README gives them.

#include <cstdio>
#include <optional>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/store.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

namespace {

struct TestRunner {
    int passed = 0, failed = 0;
    void check(bool ok, const char* expression, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("FAILED: %s (%s:%d)\n", expression, file, line);
        }
    }
};

TestRunner g_runner;

#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

int g_innerRuns = 0;
int g_outerRuns = 0;

Element Inner(std::string name) {
    ++g_innerRuns;
    const auto count = watch(0);
    return Button(name + " " + std::to_string(count), [count] { count = count + 1; });
}

Element Outer() {
    ++g_outerRuns;
    const auto count = watch(0);
    return Column(Button("outer " + std::to_string(count), [count] { count = count + 1; }),
                  Section(Inner, "a"), Section(Inner, "b"));
}

Element OuterWithCall() {
    ++g_outerRuns;
    return Column(Inner("called"));
}

void click(test::Scene& scene, const char* text) {
    scene.clickText(text);
    scene.frame();
}

bool shows(const test::Scene& scene, const std::string& text) {
    for (const std::string& drawn : scene.canvas.texts()) {
        if (drawn == text) {
            return true;
        }
    }
    return false;
}

// One function placed twice is two sections. Each keeps its own count, also when the
// section around them runs again.
void test_each_section_has_its_own_state() {
    test::Scene scene(elementRoot(Outer));
    click(scene, "a 0");
    click(scene, "outer 0");
    CHECK(shows(scene, "a 1"));
    CHECK(shows(scene, "b 0"));
    CHECK(shows(scene, "outer 1"));
}

void test_a_change_runs_the_section_and_those_inside() {
    test::Scene scene(elementRoot(Outer));
    scene.frame();
    g_outerRuns = g_innerRuns = 0;
    click(scene, "a 0");
    CHECK(g_outerRuns == 0);
    CHECK(g_innerRuns == 1);   // not the one next to it
    click(scene, "outer 0");
    CHECK(g_outerRuns == 1);
    CHECK(g_innerRuns == 3);   // both inside of it
}

// The section that makes a state does not redraw when only one inside reads it.
void test_a_change_runs_the_section_that_reads() {
    int makerRuns = 0, readerRuns = 0;
    const auto reader = [&readerRuns](State<int> count) {
        ++readerRuns;
        return Text("read " + std::to_string(count));
    };
    test::Scene scene(elementRoot([&] {
        ++makerRuns;
        const auto count = watch(0);
        return Column(Button("add", [count] { count = count + 1; }), Section(reader, count));
    }));
    scene.frame();
    makerRuns = readerRuns = 0;
    click(scene, "add");
    CHECK(shows(scene, "read 1"));
    CHECK(makerRuns == 0);
    CHECK(readerRuns == 1);
}

void test_what_a_section_keeps_goes_with_it() {
    struct Kept {
        ~Kept() { ++destroyed; }
        int& destroyed;
    };
    int destroyed = 0;
    const auto open = State(true);
    const auto section = [&destroyed] {
        store<Kept>(destroyed);
        return Inner("inside");
    };
    test::Scene scene(elementRoot([&] { return Column(If(open, section)); }));
    click(scene, "inside 0");
    CHECK(shows(scene, "inside 1"));
    open = false;
    scene.frame();
    CHECK(destroyed == 1);
    open = true;
    scene.frame();
    CHECK(shows(scene, "inside 0"));
}

// A value that may be missing: a plain `if` in the section, also around a watch.
struct Ship {
    std::string name;
};

Element ShipPanel(State<std::optional<Ship>> ship) {
    if (!ship.value()) return Text("no ship");
    const auto label = watch(std::string("ship"));
    return Text("{} {}", label, ship.value()->name);
}

void test_a_value_that_may_be_missing() {
    const State<std::optional<Ship>> ship{std::nullopt};
    test::Scene scene(elementRoot([ship] { return Column(Section(ShipPanel, ship)); }));
    scene.frame();
    CHECK(shows(scene, "no ship"));
    ship.set(Ship{"Lobo Marinho"});
    scene.frame();
    CHECK(shows(scene, "ship Lobo Marinho"));
    ship.set(std::nullopt);
    scene.frame();
    CHECK(shows(scene, "no ship"));
    CHECK(scene.errors.empty());
}

void test_a_call_stays_in_the_section_around_it() {
    test::Scene scene(elementRoot(OuterWithCall));
    scene.frame();
    g_outerRuns = 0;
    click(scene, "called 0");
    CHECK(shows(scene, "called 1"));
    CHECK(g_outerRuns == 1);
}

} // namespace

int main() {
    test_each_section_has_its_own_state();
    test_a_change_runs_the_section_and_those_inside();
    test_a_change_runs_the_section_that_reads();
    test_what_a_section_keeps_goes_with_it();
    test_a_value_that_may_be_missing();
    test_a_call_stays_in_the_section_around_it();
    std::printf("Section tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
