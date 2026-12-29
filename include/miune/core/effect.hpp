// Miune — LaunchedEffect-style side effects for the DSL, built on real
// C++20 coroutines.
//
// Mirrors Jetpack Compose:
//
//   LaunchedEffect(0, [progress]() -> Effect {
//       while (true) {
//           co_await delay(50);              // ≈ the host timer tick
//           progress = progress + 0.01f;
//       }
//   });
//
//   LaunchedEffect(0, [t]() -> Effect {
//       long long ns = co_await withFrameNanos();   // ≈ the per-frame tick
//       t = ns;
//   });
//
// Semantics match Compose: the block runs when the section enters
// composition, is cancelled and restarted when the key changes (State keys
// are read by value and subscribed, so a changed key recomposes the section),
// and is cancelled when the section leaves composition or does not reach the
// call any more, as in an `if`.
//
// LaunchedEffect is a statement, not a widget: call it in any section before
// the return. The host loop drives the scheduler: App
// calls Composer::runEffects() before each frame and when the next effect is
// due (Composer::nextEffectDeadlineMs()), or on every tick of a fixed
// AppConfig::timerIntervalMs.

#pragma once

#include <coroutine>
#include <exception>
#include <functional>
#include <optional>
#include <source_location>
#include <type_traits>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/cross_thread_state.hpp"

namespace miune { inline namespace v1 {

class Effect;   // coroutine type; the return type of LaunchedEffect blocks

namespace detail {

// TLS plumbing: set by LaunchedEffect right before invoking the user's block
// so the coroutine's promise can reach its effect state and scheduler entry.
// inline: one definition shared by every translation unit that includes this.
inline thread_local std::function<void()> tlsEffectOnComplete;
inline thread_local int tlsEffectEntryId = -1;
// Set while a coroutine is being created/resumed so a throwing effect body is
// reported through the owning Composer's error handler instead of
// std::terminate().
inline thread_local std::function<void(std::exception_ptr)> tlsEffectOnError;

// Key handling: plain keys compare by value; State keys are unwrapped to
// their current value. Reading a State key subscribes the section to it: a
// changed key recomposes the section and restarts the effect.
template <typename T> struct EffectKeyValue { using type = T; };
template <typename T> struct EffectKeyValue<State<T>> { using type = T; };
template <typename T> struct EffectKeyValue<CrossThreadState<T>> { using type = T; };

template <typename T>
const T& effectKeyValue(const T& key) { return key; }
template <typename T>
T effectKeyValue(const State<T>& key) { return key.copy(); }
template <typename T>
T effectKeyValue(const CrossThreadState<T>& key) { return key.copy(); }

// One LaunchedEffect call of a section, which keeps it. It ends with the section, or
// when a run of the section does not reach the call.
template <typename Key, typename Block>
class RunningEffect {
public:
    explicit RunningEffect(Composer& composer) : m_composer(composer) {}
    RunningEffect(const RunningEffect&) = delete;
    RunningEffect& operator=(const RunningEffect&) = delete;
    ~RunningEffect() { stop(); }

    // Starts the block the first time and when the key is another one.
    template <typename F>
    void run(Key key, F&& block);

private:
    void stop() {
        m_composer.removeEffect(m_entryId);   // destroys a suspended coroutine
        m_entryId = -1;
    }

    Composer& m_composer;
    std::optional<Key> m_key;
    // The coroutine uses what the block captured, so the block stays as long as it.
    std::optional<Block> m_block;
    std::coroutine_handle<> m_coroutine;   // null when it ran to its end
    int m_entryId = -1;                    // in the scheduler of the Composer
};

} // namespace detail

// ---------------------------------------------------------------------------
// Effect — the coroutine type returned by LaunchedEffect blocks:
//
//   [](...) -> Effect { ... co_await delay(50); ... }
//
// The coroutine is created suspended; LaunchedEffect resumes it right away and
// it runs until the first co_await. When it reaches the end it self-destroys
// (final_suspend destroys the frame and notifies the effect state). That is
// why it must not start by itself: an effect that never waits would free its
// frame while the function creating the coroutine is still running, and GCC 15
// reads the frame once more there.
// ---------------------------------------------------------------------------
class Effect {
public:
    struct promise_type {
        // User-provided on purpose: without it promise_type is an aggregate,
        // and GCC initializes onComplete from the coroutine lambda's closure
        // (the promise constructor is tried with the coroutine's arguments).
        promise_type() {}

        std::function<void()> onComplete = detail::tlsEffectOnComplete;
        int effectEntryId = detail::tlsEffectEntryId;
        std::function<void(std::exception_ptr)> onError = detail::tlsEffectOnError;

        Effect get_return_object();   // defined below (needs handle_type)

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

        // A throwing effect body must NOT std::terminate() the app: report it
        // through the owning Composer's error handler. Returning normally
        // (without rethrowing) makes the coroutine reach final_suspend, whose
        // FinalAwaiter destroys the frame and marks the effect finished, so it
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

    Effect(handle_type h) : h_(h) {}
    Effect(const Effect&) = delete;
    Effect& operator=(const Effect&) = delete;
    Effect(Effect&& o) noexcept : h_(o.h_) { o.h_ = nullptr; }
    Effect& operator=(Effect&& o) noexcept {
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

inline Effect Effect::promise_type::get_return_object() {
    return Effect{handle_type::from_promise(*this)};
}

// ---------------------------------------------------------------------------
// Awaitables usable inside an Effect block.
// ---------------------------------------------------------------------------
struct DelayAwaiter {
    long long ms;
    bool await_ready() const noexcept { return detail::tlsCurrentComposer == nullptr; }
    void await_suspend(std::coroutine_handle<> h) const noexcept {
        Composer* c = detail::tlsCurrentComposer;
        if (!c) return;
        auto& p =
            std::coroutine_handle<Effect::promise_type>::from_address(h.address()).promise();
        c->scheduleEffectDelay(p.effectEntryId, ms);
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
            std::coroutine_handle<Effect::promise_type>::from_address(h.address()).promise();
        c->scheduleEffectFrame(p.effectEntryId);
    }
    long long await_resume() const noexcept {
        if (!comp) return 0;
        return nanos ? comp->nowMs() * 1000000LL : comp->nowMs();
    }
};

inline DelayAwaiter delay(long long milliseconds) { return {milliseconds}; }
inline FrameAwaiter withFrameNanos() { return {nullptr, true}; }
inline FrameAwaiter withFrameMillis() { return {nullptr, false}; }

// ---------------------------------------------------------------------------
// LaunchedEffect — runs a side-effect coroutine while the enclosing section
// is in composition. Restarts when the key changes; cancels when the
// section leaves composition. Usage (a statement inside any section):
//
//   static auto ProgressCard(State<float> progress) {
//       LaunchedEffect(0, [progress]() -> Effect {
//           while (true) { co_await delay(50); progress = progress + 0.01f; }
//       });
//       return Column(...);
//   }
//
// The key defaults to "run once" when omitted (LaunchedEffect(block)); pass a
// value (or a State) to restart on change.
// ---------------------------------------------------------------------------
template <typename K, typename F>
void LaunchedEffect(K key, F&& block,
                    detail::CallInSection call = std::source_location::current()) {
    using Key = typename detail::EffectKeyValue<K>::type;
    using Running = detail::RunningEffect<Key, std::decay_t<F>>;
    detail::keepInSection<Running>([] { return Running(*detail::tlsCurrentComposer); }, call.where)
        .run(detail::effectKeyValue(key), std::forward<F>(block));
}

// Runs once.
template <typename F>
void LaunchedEffect(F&& block, detail::CallInSection call = std::source_location::current()) {
    LaunchedEffect(0, std::forward<F>(block), call);
}

namespace detail {

template <typename Key, typename Block>
template <typename F>
void RunningEffect<Key, Block>::run(Key key, F&& block) {
    if (m_key && *m_key == key) {
        return;
    }
    stop();
    m_key = std::move(key);
    m_block.emplace(std::forward<F>(block));

    // Before the block runs: its first co_await needs the id.
    m_entryId = m_composer.addEffect(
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

    tlsEffectEntryId = m_entryId;
    tlsEffectOnComplete = [this] { m_coroutine = nullptr; };
    tlsEffectOnError = [composer = &m_composer](std::exception_ptr error) {
        composer->reportError("LaunchedEffect threw: " + describeException(error));
    };
    // The section does not redraw for what the block reads.
    m_composer.outsideSection([this] {
        const Effect effect = (*m_block)();
        tlsEffectEntryId = -1;
        tlsEffectOnComplete = nullptr;
        tlsEffectOnError = nullptr;
        m_coroutine = effect.handle();
        m_coroutine.resume();   // up to the first co_await
    });
}

} // namespace detail

} // namespace v1
} // namespace miune
