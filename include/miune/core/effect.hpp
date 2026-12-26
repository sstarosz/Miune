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
// are read by value and subscribed, so a changed key recomposes the effect
// group), and is cancelled when the section leaves composition.
//
// LaunchedEffect is a statement, not a widget: call it at the top of any
// section (before the return). The host loop drives the scheduler: App
// calls Composer::runEffects() before each frame and when the next effect is
// due (Composer::nextEffectDeadlineMs()), or on every tick of a fixed
// AppConfig::timerIntervalMs.

#pragma once

#include <coroutine>
#include <exception>
#include <functional>
#include <memory>

#include "miune/core/composer.hpp"
#include "miune/core/shared_state.hpp"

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
// their current value. Reading a State key inside the effect group also
// subscribes the group to it — a changed key recomposes the group and
// restarts the effect, exactly Compose's key semantics.
template <typename T> struct EffectKeyValue { using type = T; };
template <typename T> struct EffectKeyValue<State<T>> { using type = T; };
template <typename T> struct EffectKeyValue<SharedState<T>> { using type = T; };

template <typename T>
const T& effectKeyValue(const T& key) { return key; }
template <typename T>
T effectKeyValue(const State<T>& key) { return key.copy(); }
template <typename T>
T effectKeyValue(const SharedState<T>& key) { return key.copy(); }

template <typename V>
struct EffectState {
    V lastKey{};
    bool hasKey = false;
    bool running = false;
    bool finished = false;             // coroutine ran to completion
    std::coroutine_handle<> handle;    // non-null while suspended
    int entryId = -1;                  // scheduler entry id
    // The user's coroutine block, owned by the effect state for as long as the
    // effect lives. The coroutine frame references the closure's captured
    // state DIRECTLY (MSVC does not copy the closure into the frame when it is
    // invoked as an lvalue), so the closure must outlive the suspended
    // coroutine. The enclosing group's fn is replaced on every recomposition
    // (matchChildGroup), which would destroy a closure captured there while
    // the coroutine is suspended -> use-after-free on the next resume.
    std::shared_ptr<std::function<Effect()>> blockFn;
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
inline void LaunchedEffect(K key, F&& block) {
    Composer* c = detail::tlsCurrentComposer;
    if (!c || c->activeGroupId() < 0) return;   // not inside a composition

    using V = typename detail::EffectKeyValue<typename std::decay<K>::type>::type;

    auto body = [c, key, block = std::forward<F>(block)](ComposeScope&) mutable {
        auto st = c->keep<std::shared_ptr<detail::EffectState<V>>>(
            [] { return std::make_shared<detail::EffectState<V>>(); });

        const V k = detail::effectKeyValue(key);

        if (st->running && (!st->hasKey || !(st->lastKey == k))) {
            c->removeEffect(st->entryId);   // cancels the old coroutine
            st->running = false;
            st->hasKey = false;
        }
        if (!st->running) {
            st->lastKey = k;
            st->hasKey = true;
            st->running = true;
            st->finished = false;

            // Register the scheduler entry BEFORE invoking the block: the
            // first co_await inside the coroutine needs its entry id.
            st->entryId = c->addEffect(
                [c, st]() {
                    if (!st || st->finished || !st->handle) return;
                    detail::tlsCurrentComposer = c;
                    st->handle.resume();
                    detail::tlsCurrentComposer = nullptr;
                },
                [st]() {
                    if (st && st->handle) {
                        st->handle.destroy();
                        st->handle = std::coroutine_handle<>{};
                        st->finished = true;
                    }
                });

            // Adopt the user's block into storage owned by the effect state
            // (see EffectState::blockFn): the coroutine frame references the
            // closure's captures directly, so the closure must survive the
            // enclosing group's fn being replaced by recomposition. The old
            // coroutine (if any) was already cancelled above, so replacing the
            // closure here cannot orphan a live frame.
            st->blockFn = std::make_shared<std::function<Effect()>>(std::move(block));

            detail::tlsEffectOnComplete = [st]() {
                st->handle = std::coroutine_handle<>{};
                st->finished = true;
            };
            detail::tlsEffectEntryId = st->entryId;
            detail::tlsEffectOnError = [c](std::exception_ptr ep) {
                c->reportError("LaunchedEffect threw: " +
                               miune::describeException(ep));
            };

            Effect task = (*st->blockFn)();

            detail::tlsEffectEntryId = -1;
            detail::tlsEffectOnComplete = nullptr;
            detail::tlsEffectOnError = nullptr;

            const auto handle = task.handle();
            handle.resume();   // destroys the coroutine if it runs to its end
            if (!st->finished) st->handle = handle;
        }

        // When this group leaves composition, cancel the effect.
        c->currentGroup().onDeactivate = [c, st]() { c->removeEffect(st->entryId); };
    };

    Group* g = c->beginNestedGroup(std::move(body));
    c->runGroupBody(*g);
}

// Convenience: run once (key never changes). Equivalent to LaunchedEffect(0, block).
template <typename F>
inline void LaunchedEffect(F&& block) {
    LaunchedEffect(0, std::forward<F>(block));
}

} // namespace v1
} // namespace miune
