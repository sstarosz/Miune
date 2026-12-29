// Miune - tests for reading and changing a state with words: value(), set(),
// update() and copy(), and for a State that acts as its value.

#include <cstdio>
#include <format>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/cross_thread_state.hpp"
#include "miune/core/state.hpp"
#include "miune/core/keep.hpp"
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

// Counts its copies.
struct Track {
    Track() = default;
    Track(const Track& other) : points(other.points) { ++copies; }
    Track& operator=(const Track& other) {
        points = other.points;
        ++copies;
        return *this;
    }
    Track(Track&&) = default;
    Track& operator=(Track&&) = default;

    std::vector<int> points;
    static inline int copies = 0;
};

static_assert(std::is_same_v<decltype(State<Track>().value()), const Track&>);
static_assert(std::is_same_v<decltype(State<Track>().copy()), Track>);
static_assert(std::is_same_v<decltype(CrossThreadState<Track>().copy()), Track>);

// Another thread may write a CrossThreadState at any moment, so it hands out no
// reference to its value.
template <typename S>
concept HasValue = requires(const S& state) { state.value(); };
static_assert(HasValue<State<Track>>);
static_assert(!HasValue<CrossThreadState<Track>>);

// A State reads as its value without a copy, except from a temporary, which may
// take its value with it.
static_assert(std::is_same_v<decltype(std::declval<const State<Track>&>().operator const Track&()),
                             const Track&>);
static_assert(std::is_convertible_v<State<Track>, Track>);

// += is there only when the value has it.
template <typename T, typename V>
concept CanAdd = requires(const State<T>& state, const V& by) { state += by; };
static_assert(CanAdd<int, int>);
static_assert(CanAdd<std::string, const char*>);
static_assert(!CanAdd<Track, int>);
static_assert(!CanAdd<int, std::string>);

template <typename S>
concept CanIncrement = requires(const S& state) { ++state; };
static_assert(CanIncrement<State<int>>);
static_assert(!CanIncrement<State<std::string>>);
static_assert(CanIncrement<CrossThreadState<int>>);
static_assert(!CanIncrement<CrossThreadState<std::string>>);

// A state does not look like a pointer, and a shared one is read only with copy().
template <class S>
concept LooksLikeAPointer = requires(const S& s) { s.get(); } || requires(const S& s) { *s; } ||
                            requires(const S& s) { s.operator->(); };
static_assert(!LooksLikeAPointer<State<int>>);
static_assert(!LooksLikeAPointer<CrossThreadState<int>>);
static_assert(std::is_convertible_v<State<bool>, bool>);
static_assert(!std::is_convertible_v<CrossThreadState<bool>, bool>);

void test_reads_as_its_value() {
    const auto track = State(Track{});
    Track::copies = 0;
    const Track& now = track;
    CHECK(&now == &track.value());
    CHECK(Track::copies == 0);

    const auto speed = State(12.34);
    CHECK(std::format("{:.1f} kn", speed) == "12.3 kn");
    const int whole = State(7);
    CHECK(whole == 7);
}

void test_changes_as_its_value() {
    const auto count = State(1);
    count = count + 1;
    CHECK(count == 2);
    count += 5;
    CHECK(count == 7);
    count -= 3;
    CHECK(count == 4);
    ++count;
    ++count;
    --count;
    CHECK(count == 5);
    count += count;
    CHECK(count == 10);

    const auto name = State(std::string("Mi"));
    name += "une";
    CHECK(name.value() == "Miune");
}

// Each operator redraws the section, and reading in std::format counts as a read.
void test_operators_redraw() {
    test::Scene scene(elementRoot([] {
        const auto count = watch(0);
        return Column(Text(std::format("count {}", count)),
                      Button("add", Modifier{}.clickable([count] { count += 2; })),
                      Button("next", Modifier{}.clickable([count] { ++count; })));
    }));
    CHECK(scene.canvas.findText("count 0") != nullptr);
    scene.clickText("add");
    scene.frame();
    CHECK(scene.canvas.findText("count 2") != nullptr);
    scene.clickText("next");
    scene.frame();
    CHECK(scene.canvas.findText("count 3") != nullptr);
}

void test_value_does_not_copy() {
    const auto track = State(Track{});
    Track::copies = 0;
    const Track& first = track.value();
    const Track& second = track.value();
    CHECK(&first == &second);
    CHECK(Track::copies == 0);

    const Track mine = track.copy();
    CHECK(Track::copies == 1);
    CHECK(&mine != &first);
}

void test_update_changes_in_place_and_redraws() {
    int runs = 0;
    Track::copies = 0;
    test::Scene scene(elementRoot([&runs] {
        ++runs;
        const auto track = watch(Track{});
        return Button(std::to_string(track.value().points.size()) + " points",
                      Modifier{}.clickable([track] {
                          track.update([](Track& changed) { changed.points.push_back(7); });
                      }));
    }));
    Track::copies = 0;
    scene.clickText("0 points");
    scene.frame();
    CHECK(scene.canvas.findText("1 points") != nullptr);
    CHECK(runs == 2);
    CHECK(Track::copies == 0);
}

void test_set() {
    const auto count = State(1);
    count.set(count.value() + 1);
    CHECK(count.value() == 2);
}

// While a section is built, a state that other threads write stays the same.
void test_shared_copy_in_a_section() {
    const CrossThreadState<int> count(5);
    int first = 0, second = 0;
    test::Scene scene(elementRoot([&] {
        first = count.copy();
        std::thread([count] { count.set(6); }).join();
        second = count.copy();
        return Text(std::to_string(second));
    }));
    CHECK(first == 5);
    CHECK(second == 5);
    CHECK(count.copy() == 6);
}

// A write on another thread redraws the section that read a copy.
void test_shared_copy_redraws() {
    const CrossThreadState<Track> track;
    test::Scene scene(elementRoot(
        [track] { return Text(std::to_string(track.copy().points.size()) + " points"); }));
    CHECK(scene.canvas.findText("0 points") != nullptr);
    std::thread([track] { track.update([](Track& changed) { changed.points.push_back(4); }); })
        .join();
    scene.frame();
    CHECK(scene.canvas.findText("1 points") != nullptr);
    CHECK(scene.errors.empty());
}

// An action and another thread get the newest value.
void test_shared_copy_elsewhere() {
    const CrossThreadState<int> count(5);
    int inAction = 0;
    test::Scene scene(elementRoot([&] {
        return Button("read", Modifier{}.clickable([&] { inAction = count.copy(); }));
    }));
    count.set(6);
    scene.clickText("read");
    CHECK(inAction == 6);

    int onThread = 0;
    std::thread([count, &onThread] { onThread = count.copy(); }).join();
    CHECK(onThread == 6);
    CHECK(scene.errors.empty());
}

} // namespace

int main() {
    test_reads_as_its_value();
    test_changes_as_its_value();
    test_operators_redraw();
    test_value_does_not_copy();
    test_update_changes_in_place_and_redraws();
    test_set();
    test_shared_copy_in_a_section();
    test_shared_copy_redraws();
    test_shared_copy_elsewhere();
    std::printf("State tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
