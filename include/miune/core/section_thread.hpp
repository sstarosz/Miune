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
#include "miune/core/store.hpp"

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

template <typename T, typename... Args>
class ThreadOwner;

} // namespace detail

// The thread, seen from the function that runs on it: publish() for its results,
// waitFor() and running() to know when to return.
template <typename T>
class WorkerThread {
public:
    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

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

private:
    template <typename, typename...>
    friend class detail::ThreadOwner;

    WorkerThread(std::stop_token stop, std::shared_ptr<detail::Handover<T>> handover)
        : m_stop(std::move(stop)), m_handover(std::move(handover)) {}

    std::stop_token m_stop;
    std::shared_ptr<detail::Handover<T>> m_handover;
    std::mutex m_mutex;
    std::condition_variable_any m_stopped;
};

namespace detail {

// The thread and what it runs. The section keeps it.
template <typename T, typename... Args>
class ThreadOwner {
public:
    using Work = std::function<void(WorkerThread<T>&, Args...)>;

    ThreadOwner(Composer& composer, Work work)
        : m_composer(&composer), m_work(std::move(work)) {
        m_handover->ui = composer.postQueue();
    }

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
                "function, and wait with worker.waitFor().");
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
                WorkerThread<T> worker(std::move(stop), m_handover);
                m_work(worker, std::forward<Args>(args)...);
            } catch (...) {
                error = "a section thread threw: " + describeException(std::current_exception());
            }
            m_handover->ui->post(
                [running = m_running, composer = m_composer, error = std::move(error)] {
                    running.set(false);
                    if (!error.empty()) {
                        composer->reportError(error);
                    }
                });
        });
    }
    void requestStop() { m_thread.request_stop(); }

    const State<T>& shown() const { return m_handover->shown; }
    const State<bool>& running() const { return m_running; }

private:
    static constexpr std::chrono::milliseconds longestWait{100};

    Composer* m_composer;
    Work m_work;
    std::shared_ptr<Handover<T>> m_handover = std::make_shared<Handover<T>>();
    State<bool> m_running;
    std::jthread m_thread;
};

} // namespace detail

// The thread, seen from the section. A copy means the same thread, so capture it by
// value. The thread ends with the section that made it; a SectionThread that lives
// longer keeps only the last value.
//
// Only for the UI thread, like a State.
template <typename T, typename... Args>
class SectionThread {
public:
    explicit SectionThread(const std::shared_ptr<detail::ThreadOwner<T, Args...>>& worker)
        : m_worker(worker), m_shown(worker->shown()), m_running(worker->running()) {}

    // The newest published value, T{} before the first one. Good until the next frame.
    [[nodiscard]] const T& value() const { return m_shown.value(); }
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
    std::weak_ptr<detail::ThreadOwner<T, Args...>> m_worker;
    State<T> m_shown;
    State<bool> m_running;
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
    using Worker = ThreadOwner<T, Args...>;
    using Handle = SectionThread<T, Args...>;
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
                  "WorkerThread<Result>& first: void Measure(WorkerThread<Reading>& worker).");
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

// The worker of this place in the section, made on the first run.
template <typename F>
auto& keepWorker(F&& work, bool start, const std::source_location& where) {
    using Worker = typename decltype(sectionThreadTypes<std::decay_t<F>>())::Worker;
    return keepInSection<std::shared_ptr<Worker>>([&] {
        auto worker = std::make_shared<Worker>(*tlsCurrentComposer, std::forward<F>(work));
        if constexpr (requires { worker->startThread(); }) {
            if (start) {
                worker->startThread();
            }
        }
        return worker;
    }, where);
}

} // namespace detail

// Starts a thread when the section appears, and runs work on it. When the section leaves
// the screen, work is asked to return, and the UI thread waits until it has. A covered or
// minimized window does not end it.
template <typename F>
[[nodiscard]] auto startSectionThread(
    F&& work, const std::source_location& where = std::source_location::current()) {
    using Types = decltype(detail::sectionThreadTypes<std::decay_t<F>>());
    detail::checkThreadWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        static_assert(Types::noArguments,
                      "miune: startSectionThread starts the thread itself and has no arguments "
                      "for it. Use prepareSectionThread() and startThread(arguments).");
        return typename Types::Handle(detail::keepWorker(std::forward<F>(work), true, where));
    }
}

// Makes a section thread without starting it. startThread() does that, such as in a
// button's action, and again after it has ended. It ends with the section.
template <typename F>
[[nodiscard]] auto prepareSectionThread(
    F&& work, const std::source_location& where = std::source_location::current()) {
    using Types = decltype(detail::sectionThreadTypes<std::decay_t<F>>());
    detail::checkThreadWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        return typename Types::Handle(detail::keepWorker(std::forward<F>(work), false, where));
    }
}

} // namespace v1
} // namespace miune
