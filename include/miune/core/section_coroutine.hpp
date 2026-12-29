// Miune — section coroutines: code that waits in the middle, on the UI thread.
//
//   startSectionCoroutine([progress]() -> SectionCoroutine {
//       while (true) {
//           co_await delay(50);                     // the UI goes on meanwhile
//           progress += 0.01f;
//       }
//   });
//
//   startSectionCoroutine([t]() -> SectionCoroutine {
//       while (true) t = co_await withFrameMillis();   // once per frame
//   });
//
// It starts when the section appears, and ends when the section leaves the screen or no
// longer reaches the call, as in an `if`. A function with parameters gets them after it, and
// starts again when one changes:
//
//   SectionCoroutine ShowForAMoment(int item, State<int> shown);
//
//   startSectionCoroutine(ShowForAMoment, selected, shown);   // again for each new item
//
// It is not a thread: slow work in it holds up the window. Use startSectionThread() for
// that (section_thread.hpp).
//
// The host drives it: App calls Composer::runCoroutines() before each frame and when the
// next one is due (Composer::nextCoroutineDeadlineMs()), or on every tick of a fixed
// AppConfig::timerIntervalMs.

#pragma once

#include <concepts>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <functional>
#include <optional>
#include <source_location>
#include <tuple>
#include <type_traits>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/cross_thread_state.hpp"
#include "miune/core/keep.hpp"

namespace miune { inline namespace v1 {

class SectionCoroutine;

namespace detail {

// TLS plumbing: set by startSectionCoroutine right before calling the function
// so the coroutine's promise can reach its coroutine state and scheduler entry.
// inline: one definition shared by every translation unit that includes this.
inline thread_local std::function<void()> tlsCoroutineOnComplete;
inline thread_local int tlsCoroutineEntryId = -1;
// Set while a coroutine is being created/resumed so a throwing coroutine body is
// reported through the owning Composer's error handler instead of
// std::terminate().
inline thread_local std::function<void(std::exception_ptr)> tlsCoroutineOnError;

// Whether an argument is still the same one. For a state that is the handle: its value may
// change while the coroutine runs, which reads and writes it.
template <typename T>
bool sameArgument(const T& a, const T& b) {
    static_assert(std::equality_comparable<T>,
                  "miune: a section coroutine starts again when an argument changes, so each "
                  "argument needs ==. Give its type one: bool operator==(const Ship&) const = "
                  "default;");
    if constexpr (std::equality_comparable<T>) {
        return a == b;
    } else {
        return false;
    }
}
template <typename T>
bool sameArgument(const State<T>& a, const State<T>& b) {
    return a.isSameState(b);
}
template <typename T>
bool sameArgument(const CrossThreadState<T>& a, const CrossThreadState<T>& b) {
    return a.isSameState(b);
}
template <typename... Ts>
bool sameArguments(const std::tuple<Ts...>& a, const std::tuple<Ts...>& b) {
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (sameArgument(std::get<I>(a), std::get<I>(b)) && ...);
    }(std::index_sequence_for<Ts...>{});
}

// What the coroutine keeps for its function: each argument as the type of its parameter,
// so a State<int> for an int is its value now.
template <typename Function>
struct CoroutineParameters {
    static constexpr bool valid = false;
};
template <typename... Ps>
struct CoroutineParameters<std::function<SectionCoroutine(Ps...)>> {
    static constexpr bool valid = true;
    static constexpr bool owned = (!borrowsData<std::decay_t<Ps>> && ...);
    static constexpr bool shared =
        ((std::is_lvalue_reference_v<Ps> && !std::is_const_v<std::remove_reference_t<Ps>>) || ...);
    using Kept = std::tuple<std::decay_t<Ps>...>;
    template <typename... Args>
    static consteval bool accepts() {
        if constexpr (sizeof...(Args) == sizeof...(Ps)) {
            return (std::is_convertible_v<Args, std::decay_t<Ps>> && ...);
        } else {
            return false;
        }
    }
};
template <typename F>
consteval auto coroutineParameters() {
    if constexpr (requires(F f) { std::function{std::move(f)}; }) {
        return CoroutineParameters<decltype(std::function{std::declval<F>()})>{};
    } else {
        return CoroutineParameters<void>{};
    }
}

// One startSectionCoroutine() call of a section, which keeps it. It ends with the section,
// or when a run of the section does not reach the call.
template <typename Function, typename Arguments>
class RunningCoroutine {
public:
    explicit RunningCoroutine(Composer& composer) : m_composer(composer) {}
    RunningCoroutine(const RunningCoroutine&) = delete;
    RunningCoroutine& operator=(const RunningCoroutine&) = delete;
    ~RunningCoroutine() { stop(); }

    // Starts the function the first time and when an argument is another one.
    template <typename F>
    void run(F&& function, Arguments arguments);

private:
    void stop() {
        m_composer.removeCoroutine(m_entryId);   // destroys a suspended coroutine
        m_entryId = -1;
    }

    Composer& m_composer;
    // The coroutine uses what the function captured and what it takes by reference, so both
    // stay as long as it.
    std::optional<Function> m_function;
    std::optional<Arguments> m_arguments;
    std::coroutine_handle<> m_coroutine;   // null when it ran to its end
    int m_entryId = -1;                    // in the scheduler of the Composer
};

} // namespace detail

// ---------------------------------------------------------------------------
// SectionCoroutine — what a function for startSectionCoroutine returns:
//
//   [](...) -> SectionCoroutine { ... co_await delay(50); ... }
//
// It is created suspended; startSectionCoroutine resumes it right away and it runs
// until the first co_await. When it reaches the end it self-destroys
// (final_suspend destroys the frame and notifies the coroutine state). That is
// why it must not start by itself: a coroutine that never waits would free its
// frame while the function creating the coroutine is still running, and GCC 15
// reads the frame once more there.
// ---------------------------------------------------------------------------
class [[nodiscard("miune: this call runs nothing. Start it with startSectionCoroutine().")]]
SectionCoroutine {
public:
    struct promise_type {
        // User-provided on purpose: without it promise_type is an aggregate,
        // and GCC initializes onComplete from the coroutine lambda's closure
        // (the promise constructor is tried with the coroutine's arguments).
        promise_type() {}

        std::function<void()> onComplete = detail::tlsCoroutineOnComplete;
        int entryId = detail::tlsCoroutineEntryId;
        std::function<void(std::exception_ptr)> onError = detail::tlsCoroutineOnError;

        SectionCoroutine get_return_object();   // defined below (needs handle_type)

        std::suspend_always initial_suspend() const noexcept { return {}; }

        struct FinalAwaiter {
            bool await_ready() const noexcept { return false; }
            void await_suspend(std::coroutine_handle<> h) const noexcept {
                auto& p =
                    std::coroutine_handle<promise_type>::from_address(h.address()).promise();
                if (p.onComplete) p.onComplete();
                h.destroy();
            }
            void await_resume() const noexcept {}
        };
        FinalAwaiter final_suspend() const noexcept { return {}; }

        void return_void() const noexcept {}

        // A throwing coroutine body must NOT std::terminate() the app: report it
        // through the owning Composer's error handler. Returning normally
        // (without rethrowing) makes the coroutine reach final_suspend, whose
        // FinalAwaiter destroys the frame and marks the coroutine finished, so it
        // is never resumed again. A throwing error handler must not escape the
        // coroutine machinery either.
        void unhandled_exception() const noexcept {
            if (onError) {
                try {
                    onError(std::current_exception());
                } catch (...) {
                }
            }
        }
    };

    // Declared AFTER promise_type so std::coroutine_handle<P> is instantiated
    // with a complete P — with an incomplete P its copy ctor/assignment are
    // deleted ([coroutine.handle.exportimport]).
    using handle_type = std::coroutine_handle<promise_type>;

    SectionCoroutine(handle_type h) : h_(h) {}
    SectionCoroutine(const SectionCoroutine&) = delete;
    SectionCoroutine& operator=(const SectionCoroutine&) = delete;
    SectionCoroutine(SectionCoroutine&& o) noexcept : h_(o.h_) { o.h_ = nullptr; }
    SectionCoroutine& operator=(SectionCoroutine&& o) noexcept {
        if (this != &o) {
            h_ = o.h_;
            o.h_ = nullptr;
        }
        return *this;
    }
    handle_type handle() const { return h_; }

private:
    handle_type h_ = nullptr;
};

inline SectionCoroutine SectionCoroutine::promise_type::get_return_object() {
    return SectionCoroutine{handle_type::from_promise(*this)};
}

// ---------------------------------------------------------------------------
// Awaitables usable inside a section coroutine.
// ---------------------------------------------------------------------------
struct DelayAwaiter {
    long long ms;
    bool await_ready() const noexcept { return detail::tlsCurrentComposer == nullptr; }
    void await_suspend(std::coroutine_handle<> h) const noexcept {
        Composer* c = detail::tlsCurrentComposer;
        if (!c) return;
        auto& p =
            SectionCoroutine::handle_type::from_address(h.address()).promise();
        c->scheduleCoroutineDelay(p.entryId, ms);
    }
    void await_resume() const noexcept {}
};

// Suspends until the next host frame (≈ Compose's withFrameNanos). Resumes
// with the current frame time — nanoseconds for withFrameNanos, milliseconds
// for withFrameMillis.
struct FrameAwaiter {
    Composer* comp = nullptr;
    bool nanos = false;
    bool await_ready() const noexcept { return detail::tlsCurrentComposer == nullptr; }
    void await_suspend(std::coroutine_handle<> h) noexcept {
        Composer* c = detail::tlsCurrentComposer;
        if (!c) return;
        comp = c;
        auto& p =
            SectionCoroutine::handle_type::from_address(h.address()).promise();
        c->scheduleCoroutineFrame(p.entryId);
    }
    long long await_resume() const noexcept {
        if (!comp) return 0;
        return nanos ? comp->nowMs() * 1000000LL : comp->nowMs();
    }
};

inline DelayAwaiter delay(long long milliseconds) { return {milliseconds}; }
inline FrameAwaiter withFrameNanos() { return {nullptr, true}; }
inline FrameAwaiter withFrameMillis() { return {nullptr, false}; }

// Starts a coroutine on the UI thread when the section appears. function is a function or a
// lambda that returns a SectionCoroutine.
template <typename F>
void startSectionCoroutine(F&& function,
                           detail::CallInSection call = std::source_location::current()) {
    static_assert(std::is_invocable_r_v<SectionCoroutine, std::decay_t<F>&>,
                  "miune: pass a function that returns a SectionCoroutine, and then its arguments: "
                  "startSectionCoroutine(Blink, on).");
    using Running = detail::RunningCoroutine<std::decay_t<F>, std::tuple<>>;
    detail::keepInSection<Running>([] { return Running(*detail::tlsCurrentComposer); }, call.where)
        .run(std::forward<F>(function), {});
}

// The same for a function with parameters. It starts again when an argument changes, as the
// type of its parameter: a State<int> for an int is its value, and for a State<int> itself.
template <typename Call = decltype([] {}), typename F, typename... Args>
    requires(sizeof...(Args) > 0)
void startSectionCoroutine(F&& function, Args&&... args) {
    using Parameters = decltype(detail::coroutineParameters<std::decay_t<F>>());
    static_assert(Parameters::valid,
                  "miune: pass a function that returns a SectionCoroutine, and then its arguments: "
                  "startSectionCoroutine(Blink, on). A lambda needs the types of its parameters.");
    if constexpr (Parameters::valid) {
        constexpr bool accepted = Parameters::template accepts<Args...>();
        static_assert(accepted,
                      "miune: these arguments do not fit the parameters of the coroutine function. "
                      "The value of a CrossThreadState is copy().");
        static_assert(Parameters::owned,
                      "miune: this type only points at data that something else owns, which may be "
                      "gone while the coroutine waits. Use a type that holds the data, such as "
                      "std::string.");
        static_assert(!Parameters::shared,
                      "miune: the coroutine gets its own copy of each argument, so a change "
                      "through T& would be lost. To change something of the section, pass a State.");
        if constexpr (accepted && Parameters::owned && !Parameters::shared) {
            using Kept = typename Parameters::Kept;
            using Running = detail::RunningCoroutine<std::decay_t<F>, Kept>;
            // Call is another type for each call in the code, as in keep().
            using Here = detail::ObjectOf<Running, Call>;
            detail::keepInSection<Here>([] { return Here{Running(*detail::tlsCurrentComposer)}; })
                .value.run(std::forward<F>(function), Kept(std::forward<Args>(args)...));
        }
    }
}

namespace detail {

template <typename Function, typename Arguments>
template <typename F>
void RunningCoroutine<Function, Arguments>::run(F&& function, Arguments arguments) {
    if (m_arguments && sameArguments(*m_arguments, arguments)) {
        return;
    }
    stop();
    m_arguments.emplace(std::move(arguments));
    m_function.emplace(std::forward<F>(function));

    // Before the function runs: its first co_await needs the id.
    m_entryId = m_composer.addCoroutine(
        [this] {
            if (m_coroutine) {
                tlsCurrentComposer = &m_composer;
                m_coroutine.resume();
                tlsCurrentComposer = nullptr;
            }
        },
        [this] {
            if (m_coroutine) {
                std::exchange(m_coroutine, nullptr).destroy();
            }
        });

    tlsCoroutineEntryId = m_entryId;
    tlsCoroutineOnComplete = [this] { m_coroutine = nullptr; };
    tlsCoroutineOnError = [composer = &m_composer](std::exception_ptr error) {
        composer->reportError("a section coroutine threw: " + describeException(error));
    };
    // The section does not redraw for what the function reads.
    m_composer.outsideSection([this] {
        const SectionCoroutine started = std::apply(*m_function, std::as_const(*m_arguments));
        tlsCoroutineEntryId = -1;
        tlsCoroutineOnComplete = nullptr;
        tlsCoroutineOnError = nullptr;
        m_coroutine = started.handle();
        m_coroutine.resume();   // up to the first co_await
    });
}

} // namespace detail

} // namespace v1
} // namespace miune
