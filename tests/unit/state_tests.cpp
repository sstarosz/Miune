// Miune - tests for reading and changing a state with words: value(), set(),
// update() and copy().

#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/shared_state.hpp"
#include "miune/core/state.hpp"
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
static_assert(std::is_same_v<decltype(SharedState<Track>().value()), const Track&>);
static_assert(std::is_same_v<decltype(SharedState<Track>().copy()), Track>);

void test_value_does_not_copy() {
    const auto track = mutableStateOf(Track{});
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
    const auto count = mutableStateOf(1);
    count.set(count.value() + 1);
    CHECK(count.value() == 2);
}

// While a section is built, a state that other threads write stays the same,
// so value() can hand out a reference to it.
void test_shared_value_in_a_section() {
    const SharedState<Track> track;
    track.update([](Track& changed) { changed.points = {1, 2, 3}; });
    const Track* seen = nullptr;
    bool same = false;
    Track::copies = 0;
    test::Scene scene(elementRoot([&] {
        const Track& now = track.value();
        same = &now == &track.value();
        seen = &now;
        return Text(std::to_string(now.points.size()) + " points");
    }));
    CHECK(scene.canvas.findText("3 points") != nullptr);
    CHECK(same);
    CHECK(seen != nullptr);

    std::thread([track] { track.update([](Track& changed) { changed.points.push_back(4); }); })
        .join();
    scene.frame();
    CHECK(scene.canvas.findText("4 points") != nullptr);
    CHECK(scene.errors.empty());
}

// Outside a section another thread may write at any moment: value() refuses,
// and copy() is the way.
void test_shared_value_elsewhere() {
    const SharedState<int> count(5);
    bool refused = false;
    try {
        (void)count.value();
    } catch (const std::logic_error&) {
        refused = true;
    }
    CHECK(refused);
    CHECK(count.copy() == 5);

    int onThread = 0;
    std::thread([count, &onThread] { onThread = count.copy(); }).join();
    CHECK(onThread == 5);
}

} // namespace

int main() {
    test_value_does_not_copy();
    test_update_changes_in_place_and_redraws();
    test_set();
    test_shared_value_in_a_section();
    test_shared_value_elsewhere();
    std::printf("State tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
