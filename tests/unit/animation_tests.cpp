// Miune — tests for animateTo.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "miune/core/animation.hpp"
#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using namespace std::chrono_literals;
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

// An app's own quantity.
struct Metres {
    double count = 0.0;
    bool operator==(const Metres&) const = default;
    constexpr Metres operator+(Metres other) const { return {count + other.count}; }
    constexpr Metres operator-(Metres other) const { return {count - other.count}; }
    constexpr Metres operator*(double factor) const { return {count * factor}; }
};

static_assert(Animatable<float> && Animatable<double> && Animatable<int>);
static_assert(Animatable<Color> && Animatable<Metres>);
static_assert(!Animatable<bool> && !Animatable<std::string> && !Animatable<Easing>);

// A duration has a unit: animateTo(1.f, 150) does not compile.
template <typename Duration>
concept IsDuration = requires(Duration duration) { animateTo(1.f, duration); };
static_assert(IsDuration<std::chrono::milliseconds> && IsDuration<std::chrono::seconds>);
static_assert(!IsDuration<int>);

constexpr Easing kEasings[] = {
    Easing::Steady, Easing::SpeedUp, Easing::SlowDown, Easing::SpeedUpThenSlowDown};

constexpr bool startsAndArrives() {
    for (const Easing easing : kEasings) {
        if (detail::easedPart(easing, 0.0) != 0.0 || detail::easedPart(easing, 1.0) != 1.0 ||
            detail::easedPart(easing, 7.0) != 1.0) {
            return false;
        }
    }
    return true;
}
constexpr bool neverGoesBack() {
    for (const Easing easing : kEasings) {
        for (int step = 0; step < 100; ++step) {
            if (detail::easedPart(easing, step / 100.0) >
                detail::easedPart(easing, (step + 1) / 100.0)) {
                return false;
            }
        }
    }
    return true;
}
static_assert(startsAndArrives());
static_assert(neverGoesBack());
static_assert(detail::easedPart(Easing::Steady, 0.5) == 0.5);
static_assert(detail::easedPart(Easing::SpeedUp, 0.5) == 0.125);
static_assert(detail::easedPart(Easing::SlowDown, 0.5) == 0.875);
static_assert(detail::easedPart(Easing::SpeedUpThenSlowDown, 0.5) == 0.5);

static_assert(detail::valueBetween(Colors::black, Colors::white, 0.5) == Color{128, 128, 128});
// A fade in keeps the color, and does not pass through grey.
static_assert(detail::valueBetween(Colors::transparent, Colors::white, 0.5) ==
              Color{255, 255, 255, 128});

// One value that goes to `target` in 100 ms.
template <typename T>
struct Moving {
    State<T> target;
    T shown{};
    int runs = 0;
    Scene scene;

    explicit Moving(T first,
                    Easing easing = Easing::Steady,
                    std::chrono::milliseconds duration = 100ms)
        : target(first), scene(elementRoot([this, easing, duration]() -> Element {
              ++runs;
              shown = animateTo(target.value(), duration, easing).value();
              return Text("content");
          })) {}

    void goTo(T next) {
        target.set(next);
        scene.frame();
    }
    // Neither a frame nor a wake-up is due.
    bool idle() {
        return !scene.composer.needsRepaint() && scene.composer.nextCoroutineDeadlineMs() < 0;
    }
};

bool near(double left, double right) { return std::abs(left - right) < 1e-4; }

void test_starts_at_the_target() {
    Moving<float> moving(5.f);
    CHECK(moving.shown == 5.f);
    CHECK(moving.idle());
    std::printf("ok: the first time, the value is at the target\n");
}

void test_moves_and_stops() {
    Moving<float> moving(0.f);
    moving.goTo(10.f);
    CHECK(moving.shown == 0.f);
    moving.scene.advance(25);
    CHECK(near(moving.shown, 2.5));
    moving.scene.advance(50);
    CHECK(near(moving.shown, 7.5));
    CHECK(!moving.idle());
    moving.scene.advance(25);
    CHECK(moving.shown == 10.f);
    CHECK(moving.idle());
    const int runs = moving.runs;
    CHECK(!moving.scene.advance(1000));
    CHECK(moving.runs == runs);
    std::printf("ok: the value arrives on time, and then nothing is redrawn\n");
}

void test_late_frame_does_not_overshoot() {
    Moving<float> moving(0.f, Easing::SlowDown);
    moving.goTo(10.f);
    moving.scene.advance(5000);
    CHECK(moving.shown == 10.f);
    CHECK(moving.idle());
    std::printf("ok: a late frame lands on the target\n");
}

void test_turns_around_on_the_way() {
    Moving<float> moving(0.f);
    moving.goTo(10.f);
    moving.scene.advance(60);
    CHECK(near(moving.shown, 6.0));
    moving.goTo(0.f);
    CHECK(near(moving.shown, 6.0)); // no jump
    moving.scene.advance(50);
    CHECK(near(moving.shown, 3.0));
    moving.scene.advance(50);
    CHECK(moving.shown == 0.f);
    CHECK(moving.idle());
    std::printf("ok: a new target on the way starts from where the value is\n");
}

void test_follows_a_target_that_keeps_moving() {
    Moving<float> moving(0.f);
    for (int step = 1; step <= 20; ++step) {
        moving.target.set(static_cast<float>(step));
        moving.scene.advance(16);
    }
    CHECK(moving.shown > 5.f);
    std::printf("ok: a target that changes on every frame is followed\n");
}

void test_no_duration() {
    Moving<float> moving(0.f, Easing::SlowDown, 0ms);
    moving.goTo(10.f);
    moving.scene.advance(0);
    CHECK(moving.shown == 10.f);
    CHECK(moving.idle());
    std::printf("ok: with no duration, the next frame is at the target\n");
}

void test_other_types() {
    Moving<int> pixels(0);
    pixels.goTo(-5);
    pixels.scene.advance(50);
    CHECK(pixels.shown == -3); // rounded, not cut
    pixels.scene.advance(50);
    CHECK(pixels.shown == -5);

    Moving<Color> color(Colors::black);
    color.goTo(Colors::white);
    color.scene.advance(50);
    CHECK((color.shown == Color{128, 128, 128}));

    Moving<Metres> length(Metres{2.0});
    length.goTo(Metres{4.0});
    length.scene.advance(50);
    CHECK(near(length.shown.count, 3.0));
    std::printf("ok: whole numbers, colors and an app's own quantity move too\n");
}

void test_only_the_reader_is_built_again() {
    const State<bool> on{false};
    int outer = 0;
    int inner = 0;
    Scene scene(elementRoot([on, &outer, &inner]() -> Element {
        ++outer;
        const auto width = animateTo(on.value() ? 100 : 0, 100ms);
        return Column(Text("around"), Section([width, &inner] {
                          ++inner;
                          return Box(Modifier{}.key("bar").width(width.value()).height(10));
                      }));
    }));
    on.set(true);
    scene.frame();
    const int outerBefore = outer;
    const int innerBefore = inner;
    for (int frame = 0; frame < 5; ++frame) {
        scene.advance(20);
    }
    CHECK(scene.node("bar")->bounds.w == 100);
    CHECK(outer == outerBefore);
    CHECK(inner == innerBefore + 5);
    std::printf("ok: only the section that reads the value is built again as it moves\n");
}

void test_leaves_the_screen_on_the_way() {
    const State<bool> visible{true};
    const State<float> target{0.f};
    Scene scene(elementRoot([visible, target]() -> Element {
        return Column(If(visible.value(), Section([target] {
                             return Text(std::to_string(animateTo(target.value(), 100ms).value()));
                         })));
    }));
    target.set(1.f);
    scene.frame();
    scene.advance(10);
    visible.set(false);
    scene.frame();
    CHECK(scene.composer.nextCoroutineDeadlineMs() < 0);
    CHECK(!scene.advance(10));
    CHECK(scene.errors.empty());
    std::printf("ok: an animation stops when its section leaves the screen\n");
}

// A sensor that has no value: nothing to move to, and no frame after frame for it.
void test_no_value() {
    constexpr float none = std::numeric_limits<float>::quiet_NaN();
    Moving<float> moving(1.f);
    moving.goTo(none);
    CHECK(std::isnan(moving.shown));
    CHECK(moving.idle());
    moving.goTo(3.f);
    moving.scene.advance(50);
    CHECK(near(moving.shown, 2.0)); // from the last value there was
    moving.scene.advance(50);
    CHECK(moving.shown == 3.f);

    Moving<float> late(none);
    CHECK(std::isnan(late.shown));
    CHECK(late.idle());
    late.goTo(3.f);
    CHECK(late.shown == 3.f);
    CHECK(late.idle());
    std::printf("ok: NaN is shown as it is, and starts no frames\n");
}

} // namespace

int main() {
    test_no_value();
    test_starts_at_the_target();
    test_moves_and_stops();
    test_late_frame_does_not_overshoot();
    test_turns_around_on_the_way();
    test_follows_a_target_that_keeps_moving();
    test_no_duration();
    test_other_types();
    test_only_the_reader_is_built_again();
    test_leaves_the_screen_on_the_way();
    std::printf("Animation tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
