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
// longer reaches the call, as in an `if`. With a key, startSectionCoroutine(selected, ...),
// it starts again when the key changes. A State as the key redraws the section too.
//
// It is not a thread: slow work in it holds up the window. Use startSectionThread() for
// that (section_thread.hpp).
//
// The host drives it: App calls Composer::runCoroutines() before each frame and when the
// next one is due (Composer::nextCoroutineDeadlineMs()), or on every tick of a fixed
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

class SectionCoroutine;

namespace detail {

// TLS plumbing: set by startSectionCoroutine right before invoking the user's block
// so the coroutine's promise can reach its coroutine state and scheduler entry.
// inline: one definition shared by every translation unit that includes this.
inline thread_local std::function<void()> tlsCoroutineOnComplete;
inline thread_local int tlsCoroutineEntryId = -1;
// Set while a coroutine is being created/resumed so a throwing coroutine body is
// reported through the owning Composer's error handler instead of
// std::terminate().
inline thread_local std::function<void(std::exception_ptr)> tlsCoroutineOnError;

// Key handling: plain keys compare by value; State keys are unwrapped to
// their current value. Reading a State key subscribes the section to it: a
// changed key recomposes the section and restarts the coroutine.
template <typename T> struct RestartKeyValue { using type = T; };
template <typename T> struct RestartKeyValue<State<T>> { using type = T; };
template <typename T> struct RestartKeyValue<CrossThreadState<T>> { using type = T; };

template <typename T>
const T& restartKeyValue(const T& key) { return key; }
template <typename T>
T restartKeyValue(const State<T>& key) { return key.copy(); }
template <typename T>
T restartKeyValue(const CrossThreadState<T>& key) { return key.copy(); }

// One startSectionCoroutine() call of a section, which keeps it. It ends with the section,
// or when a run of the section does not reach the call.
template <typename Key, typename Block>
class RunningCoroutine {
public:
    explicit RunningCoroutine(Composer& composer) : m_composer(composer) {}
    RunningCoroutine(const RunningCoroutine&) = delete;
    RunningCoroutine& operator=(const RunningCoroutine&) = delete;
    ~RunningCoroutine() { stop(); }

    // Starts the block the first time and when the key is another one.
    template <typename F>
    void run(Key key, F&& block);

private:
    void stop() {
        m_composer.removeCoroutine(m_entryId);   // destroys a suspended coroutine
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
// SectionCoroutine — what a block for startSectionCoroutine returns:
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

// Starts block on the UI thread when the section appears, and again when key changes.
template <typename K, typename F>
void startSectionCoroutine(K key, F&& block,
                           detail::CallInSection call = std::source_location::current()) {
    using Key = typename detail::RestartKeyValue<K>::type;
    using Running = detail::RunningCoroutine<Key, std::decay_t<F>>;
    detail::keepInSection<Running>([] { return Running(*detail::tlsCurrentComposer); }, call.where)
        .run(detail::restartKeyValue(key), std::forward<F>(block));
}

// Runs once.
template <typename F>
void startSectionCoroutine(F&& block,
                           detail::CallInSection call = std::source_location::current()) {
    startSectionCoroutine(0, std::forward<F>(block), call);
}

namespace detail {

template <typename Key, typename Block>
template <typename F>
void RunningCoroutine<Key, Block>::run(Key key, F&& block) {
    if (m_key && *m_key == key) {
        return;
    }
    stop();
    m_key = std::move(key);
    m_block.emplace(std::forward<F>(block));

    // Before the block runs: its first co_await needs the id.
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
    // The section does not redraw for what the block reads.
    m_composer.outsideSection([this] {
        const SectionCoroutine started = (*m_block)();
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
