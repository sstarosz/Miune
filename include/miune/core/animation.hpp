// Miune — values that move to where they should be, instead of jumping there.
//
//   const auto width = animateTo(open ? 260 : 0, 150ms);
//   Box(Modifier{}.width(width.value()), ...)
//
// The section says where the value should be. Each time that changes, the value
// sets off from where it is now and arrives after the duration.

#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <optional>
#include <source_location>
#include <type_traits>
#include <utility>

#include "miune/core/color.hpp"
#include "miune/core/keep.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/state.hpp"

namespace miune {
inline namespace v1 {

// How the speed changes on the way.
enum class Easing {
    Steady,              // the same speed all the way
    SpeedUp,             // starts slowly: for what leaves the screen
    SlowDown,            // arrives slowly: for what answers a click
    SpeedUpThenSlowDown, // both: for what moves from one place to another
};

namespace detail {

// The part of the way covered after `elapsed` of the time, both from 0 to 1.
constexpr double easedPart(Easing easing, double elapsed) {
    const double time = std::clamp(elapsed, 0.0, 1.0);
    const double left = 1.0 - time;
    switch (easing) {
    case Easing::Steady: return time;
    case Easing::SpeedUp: return time * time * time;
    case Easing::SlowDown: return 1.0 - left * left * left;
    case Easing::SpeedUpThenSlowDown:
        return time < 0.5 ? 4.0 * time * time * time : 1.0 - 4.0 * left * left * left;
    }
    return time;
}

template <typename T>
constexpr T valueBetween(const T& from, const T& to, double part) {
    if constexpr (std::integral<T>) {
        return static_cast<T>(std::llround(std::lerp(static_cast<double>(from),
                                                     static_cast<double>(to), part)));
    } else {
        return static_cast<T>(from + (to - from) * part);
    }
}

// Weighted by how opaque each color is, so that a fade from transparent shows
// only the other color, and not the black that Colors::transparent holds.
constexpr Color valueBetween(const Color& from, const Color& to, double part) {
    const double fromWeight = from.a * (1.0 - part);
    const double toWeight = to.a * part;
    const double alpha = fromWeight + toWeight;
    if (alpha <= 0.0) {
        return to.withAlpha(0);
    }
    const auto channel = [&](std::uint8_t fromChannel, std::uint8_t toChannel) {
        return static_cast<std::uint8_t>(
            (fromChannel * fromWeight + toChannel * toWeight) / alpha + 0.5);
    };
    return Color{channel(from.r, to.r),
                 channel(from.g, to.g),
                 channel(from.b, to.b),
                 static_cast<std::uint8_t>(alpha + 0.5)};
}

} // namespace detail

// What animateTo() can move: a number, a Color, or an app's own quantity that
// has +, - and * by a double.
template <typename T>
concept Animatable =
    std::copyable<T> && std::default_initializable<T> && std::equality_comparable<T> &&
    !std::same_as<T, bool> &&
    (std::same_as<T, Color> || requires(const T from, const T to, double part) {
        { from + (to - from) * part } -> std::convertible_to<T>;
    });

// What animateTo() returns: only read, since the section says where it goes.
template <typename T>
class Animated {
public:
    explicit Animated(State<T> now) : m_now(std::move(now)) {}

    // Where it is now. What reads it is redrawn as it moves.
    [[nodiscard]] T value() const { return m_missing.value_or(m_now.value()); }

    // A value that is not there, such as NaN: shown as it is, without a move.
    static Animated missing(State<T> last, T value) {
        Animated animated(std::move(last));
        animated.m_missing = std::move(value);
        return animated;
    }

private:
    State<T> m_now;
    std::optional<T> m_missing;
};

namespace detail {
template <typename T>
SectionCoroutine moveTo(T target,
                        State<T> now,
                        std::chrono::milliseconds duration,
                        Easing easing) {
    const T start = now.value();
    if (start == target) {
        co_return;
    }
    if (start != start) {   // it was NaN from the start
        now.set(target);
        co_return;
    }
    // From the frame that shows the change, so that a target that changes on every
    // frame is still followed.
    const long long startMs = tlsCurrentComposer->nowMs();
    const auto durationMs = static_cast<double>(duration.count());
    for (double elapsed = 0.0; elapsed < 1.0;) {
        const long long nowMs = co_await withFrameMillis();
        elapsed = durationMs > 0.0 ? static_cast<double>(nowMs - startMs) / durationMs : 1.0;
        now.set(elapsed < 1.0 ? valueBetween(start, target, easedPart(easing, elapsed)) : target);
    }
}
} // namespace detail

// Moves a value to `target` over `duration` whenever `target` changes. The
// first time, it is at the target already. Call it on every run of the section,
// like watch(). While nothing moves, nothing is redrawn.
template <typename T>
[[nodiscard]] Animated<T> animateTo(T target,
                                    std::chrono::milliseconds duration,
                                    Easing easing = Easing::SlowDown,
                                    detail::CallInSection call = std::source_location::current()) {
    static_assert(!std::same_as<T, bool>,
                  "miune: a bool has nothing between false and true. Animate a number: "
                  "animateTo(on ? 1.f : 0.f, 150ms).");
    static_assert(std::same_as<T, bool> || Animatable<T>,
                  "miune: animateTo moves a number, a Color, or a type with +, - and * by a "
                  "double.");
    const State<T> now = watch(target, call);
    if constexpr (Animatable<T>) {
        if (target != target) {   // NaN is on no way to anywhere
            return Animated<T>::missing(now, target);
        }
        detail::runInSection(detail::moveTo<T>, call.where, target, now, duration, easing);
    }
    return Animated<T>(now);
}

} // namespace v1
} // namespace miune
