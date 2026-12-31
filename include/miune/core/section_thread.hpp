// Miune - a thread that belongs to a section: it runs a function next to the UI thread,
// shows its result in the section, and ends with the section at the latest.
//
//   void Measure(WorkerThread<Reading>& worker) {
//       Reading reading;
//       while (worker.waitFor(1ms)) {   // false when the section leaves the screen
//           addSample(reading);
//           worker.publish(reading);
//       }
//   }
//
//   const auto reading = startSectionThread(Measure);     // starts a thread now
//   const auto exporting = prepareSectionThread(Export);  // exporting.startThread() starts it
//
// A function that shows nothing takes WorkerThread<>&. stopToken() ends a wait of the app's own:
//
//   startSectionThread([&engine](WorkerThread<>& worker) { engine.run(worker.stopToken()); });
//
// None of these calls blocks. The UI thread waits only when the section leaves the
// screen, until the function has returned.
//
// The UI thread takes over each published value between two frames. So value()
// looks at it without a copy or a lock, also in a button's action.

#pragma once

#include <chrono>
#include <concepts>
#include <condition_variable>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/post_queue.hpp"
#include "miune/core/state.hpp"
#include "miune/core/keep.hpp"

namespace miune { inline namespace v1 {

namespace detail {

// The newest published value on its way to the UI thread, and how it gets there.
template <typename T>
struct Handover {
    std::mutex mutex;
    std::optional<T> newest;
    std::shared_ptr<PostQueue> ui;
    State<T> shown; // only for the UI thread
};

template <typename Work>
struct SectionThreadTypes;

} // namespace detail

// The thread, seen from the function that runs on it. T is what it shows on the screen with
// publish(). WorkerThread<> shows nothing.
template <typename T = void>
class WorkerThread;

// What every worker has: waitFor(), running() and stopToken() to know when to return.
template <>
class WorkerThread<void> {
public:
    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

    // False once the function should return.
    [[nodiscard]] bool running() const { return !m_stop.stop_requested(); }

    // Blocks this thread, not the UI, for this time or until the function should return.
    // Returns running().
    template <typename Rep, typename Period>
    [[nodiscard]] bool waitFor(std::chrono::duration<Rep, Period> time) {
        std::unique_lock lock(m_mutex);
        m_stopped.wait_for(lock, m_stop, time, [] { return false; });
        return running();
    }

    // Asks to stop when the function should return. For what waits on its own, such as
    // std::condition_variable_any::wait(lock, stopToken, ready). A std::stop_callback on it
    // runs on the UI thread.
    [[nodiscard]] std::stop_token stopToken() const { return m_stop; }

private:
    template <typename>
    friend class WorkerThread;
    template <typename>
    friend struct detail::SectionThreadTypes;

    explicit WorkerThread(std::stop_token stop) : m_stop(std::move(stop)) {}

    std::stop_token m_stop;
    std::mutex m_mutex;
    std::condition_variable_any m_stopped;
};

template <typename T>
class WorkerThread : public WorkerThread<> {
public:
    // Shows value on the screen. Of several in one frame, only the newest is shown.
    void publish(T value) {
        std::optional<T> replaced; // destroyed after the lock
        const std::lock_guard lock(m_handover->mutex);
        replaced.swap(m_handover->newest);
        m_handover->newest.emplace(std::move(value));
        if (replaced) {
            return; // already on its way
        }
        m_handover->ui->post([handover = m_handover] {
            std::optional<T> newest;
            {
                const std::lock_guard taking(handover->mutex);
                newest.swap(handover->newest);
            }
            handover->shown.set(std::move(*newest));
        });
    }

private:
    template <typename>
    friend struct detail::SectionThreadTypes;

    WorkerThread(std::stop_token stop, std::shared_ptr<detail::Handover<T>> handover)
        : WorkerThread<>(std::move(stop)), m_handover(std::move(handover)) {}

    std::shared_ptr<detail::Handover<T>> m_handover;
};

namespace detail {

// The thread and what it runs. The section keeps it.
template <typename... Args>
class ThreadOwner {
public:
    using Work = std::function<void(std::stop_token, Args...)>;

    ThreadOwner(Composer& composer, Work work)
        : m_composer(&composer), m_ui(composer.postQueue()), m_work(std::move(work)) {}

    ThreadOwner(const ThreadOwner&) = delete;
    ThreadOwner& operator=(const ThreadOwner&) = delete;

    // Asks the function to return, and waits until it has.
    ~ThreadOwner() {
        if (!m_thread.joinable()) {
            return;
        }
        const auto asked = std::chrono::steady_clock::now();
        m_thread.request_stop();
        m_thread.join();
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - asked);
        if (waited > longestWait) {
            m_composer->reportError(
                "miune: the window stood still for " + std::to_string(waited.count()) +
                " ms, until a section thread returned. Check worker.running() more often in its "
                "function, and wait with worker.waitFor() or worker.stopToken().");
        }
    }

    void startThread(std::decay_t<Args>... args) {
        if (m_running.value()) {
            return;
        }
        m_running.set(true);
        m_thread = std::jthread([this, ... args = std::move(args)](std::stop_token stop) mutable {
            std::string error;
            try {
                m_work(std::move(stop), std::forward<Args>(args)...);
            } catch (...) {
                error = "a section thread threw: " + describeException(std::current_exception());
            }
            m_ui->post(
                [running = m_running, composer = m_composer, error = std::move(error)] {
                    running.set(false);
                    if (!error.empty()) {
                        composer->reportError(error);
                    }
                });
        });
    }
    void requestStop() { m_thread.request_stop(); }

    const State<bool>& running() const { return m_running; }

private:
    static constexpr std::chrono::milliseconds longestWait{100};

    Composer* m_composer;
    std::shared_ptr<PostQueue> m_ui;
    Work m_work;
    State<bool> m_running;
    std::jthread m_thread;
};

} // namespace detail

// The thread, seen from the section. A copy means the same thread, so capture it by
// value. The thread ends with the section that made it; a SectionThread that lives
// longer keeps only the last value.
//
// Only for the UI thread, like a State.
template <typename T = void, typename... Args>
class SectionThread;

// The thread of a function that shows nothing.
template <typename... Args>
class SectionThread<void, Args...> {
public:
    explicit SectionThread(const std::shared_ptr<detail::ThreadOwner<Args...>>& worker)
        : m_worker(worker), m_running(worker->running()) {}

    [[nodiscard]] bool running() const { return m_running.value(); }

    // Starts a thread that runs the function with these arguments, copied for it, and
    // returns at once. Does nothing while it is running.
    void startThread(std::decay_t<Args>... args) const {
        const Composer* composer = detail::tlsCurrentComposer;
        if (composer && composer->activeGroupId() >= 0) {
            throw std::logic_error("miune: startThread() while a section is built would start a "
                                   "thread again and again. Call it in an action, or use "
                                   "startSectionThread().");
        }
        if (const auto worker = m_worker.lock()) {
            worker->startThread(std::move(args)...);
        }
    }
    // Asks the function to return, and does not wait for it. running() stays true until
    // it has.
    void requestStop() const {
        if (const auto worker = m_worker.lock()) {
            worker->requestStop();
        }
    }

private:
    std::weak_ptr<detail::ThreadOwner<Args...>> m_worker;
    State<bool> m_running;
};

template <typename T, typename... Args>
class [[nodiscard]] SectionThread : public SectionThread<void, Args...> {
public:
    SectionThread(const std::shared_ptr<detail::ThreadOwner<Args...>>& worker, State<T> shown)
        : SectionThread<void, Args...>(worker), m_shown(std::move(shown)) {}

    // The newest published value, T{} before the first one. Good until the next frame.
    [[nodiscard]] const T& value() const { return m_shown.value(); }

private:
    State<T> m_shown;
};

namespace detail {

template <typename Work>
struct SectionThreadTypes {
    static constexpr bool valid = false;
};
template <typename T, typename... Args>
struct SectionThreadTypes<std::function<void(WorkerThread<T>&, Args...)>> {
    static constexpr bool valid = true;
    static constexpr bool noArguments = sizeof...(Args) == 0;
    static constexpr bool ownsArguments = (!borrowsData<std::decay_t<Args>> && ...);
    static constexpr bool sharesArguments =
        ((std::is_lvalue_reference_v<Args> && !std::is_const_v<std::remove_reference_t<Args>>) ||
         ...);
    static constexpr bool ownsResult = !borrowsData<T>;
    using Owner = ThreadOwner<Args...>;
    using Handle = SectionThread<T, Args...>;

    // What the section keeps: the thread, and the handle that shows it.
    struct Kept {
        std::shared_ptr<Owner> owner;
        Handle handle;
    };

    static Kept make(Composer& composer, std::function<void(WorkerThread<T>&, Args...)> work) {
        if constexpr (std::is_void_v<T>) {
            auto owner = std::make_shared<Owner>(
                composer, [work = std::move(work)](std::stop_token stop, Args... args) {
                    WorkerThread<> worker(std::move(stop));
                    work(worker, std::forward<Args>(args)...);
                });
            return {owner, Handle(owner)};
        } else {
            auto handover = std::make_shared<Handover<T>>();
            handover->ui = composer.postQueue();
            auto owner = std::make_shared<Owner>(
                composer, [work = std::move(work), handover](std::stop_token stop, Args... args) {
                    WorkerThread<T> worker(std::move(stop), handover);
                    work(worker, std::forward<Args>(args)...);
                });
            return {owner, Handle(owner, handover->shown)};
        }
    }
};

template <typename F>
concept KnownFunction = requires(F work) { std::function{std::move(work)}; };

template <typename F>
consteval auto sectionThreadTypes() {
    if constexpr (KnownFunction<F>) {
        return SectionThreadTypes<decltype(std::function{std::declval<F>()})>{};
    } else {
        return SectionThreadTypes<void>{};
    }
}

template <typename F>
constexpr void checkThreadWork() {
    using Types = decltype(sectionThreadTypes<F>());
    static_assert(Types::valid,
                  "miune: a section thread runs a function that returns nothing and takes "
                  "WorkerThread<Result>& first: void Measure(WorkerThread<Reading>& worker). "
                  "One that shows nothing takes WorkerThread<>&.");
    if constexpr (Types::valid) {
        static_assert(Types::ownsArguments && Types::ownsResult,
                      "miune: this type only points at data that something else owns, which may be "
                      "gone while the thread runs. Use a type that holds the data, such as "
                      "std::string.");
        static_assert(!Types::sharesArguments,
                      "miune: the thread gets its own copy of each argument. Take it by value or "
                      "as const&, and show results with worker.publish().");
    }
}

// The thread of this place in the section, made on the first run.
template <typename F>
auto keepThread(F&& work, bool start, const std::source_location& where) {
    using Types = decltype(sectionThreadTypes<std::decay_t<F>>());
    return keepInSection<typename Types::Kept>([&] {
        auto kept = Types::make(*tlsCurrentComposer, std::forward<F>(work));
        if constexpr (Types::noArguments) {
            if (start) {
                kept.owner->startThread();
            }
        }
        return kept;
    }, where).handle;
}

} // namespace detail

// Starts a thread when the section appears, and runs work on it. When the section leaves
// the screen, work is asked to return, and the UI thread waits until it has. A covered or
// minimized window does not end it.
//
// The compiler warns when the result is not used, unless work shows nothing.
template <typename F>
auto startSectionThread(F&& work,
                        detail::CallInSection call = std::source_location::current()) {
    using Types = decltype(detail::sectionThreadTypes<std::decay_t<F>>());
    detail::checkThreadWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        static_assert(Types::noArguments,
                      "miune: startSectionThread starts the thread itself and has no arguments "
                      "for it. Use prepareSectionThread() and startThread(arguments).");
        return detail::keepThread(std::forward<F>(work), true, call.where);
    }
}

// Makes a section thread without starting it. startThread() does that, such as in a
// button's action, and again after it has ended. It ends with the section.
template <typename F>
[[nodiscard]] auto prepareSectionThread(
    F&& work, detail::CallInSection call = std::source_location::current()) {
    using Types = decltype(detail::sectionThreadTypes<std::decay_t<F>>());
    detail::checkThreadWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        return detail::keepThread(std::forward<F>(work), false, call.where);
    }
}

} // namespace v1
} // namespace miune
