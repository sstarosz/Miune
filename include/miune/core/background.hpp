// Miune - work in the background: a function on a thread of its own, which belongs to
// a part of the screen and shows its result there.
//
//   void Measure(BackgroundTask<Reading>& task) {
//       Reading reading;
//       while (task.waitFor(1ms)) {   // false when the part leaves the screen
//           addSample(reading);
//           task.publish(reading);
//       }
//   }
//
//   const auto reading = runInBackground(Measure);   // starts and stops with the part
//   const auto exporting = backgroundJob(Export);    // waits for exporting.start()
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
class BackgroundWorker;

} // namespace detail

// What a function in the background gets: publish() for its results, waitFor() and
// running() to know when to stop.
template <typename T>
class BackgroundTask {
public:
    BackgroundTask(const BackgroundTask&) = delete;
    BackgroundTask& operator=(const BackgroundTask&) = delete;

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

    // False once the work should end.
    [[nodiscard]] bool running() const { return !m_stop.stop_requested(); }

    // Waits for this time, but no longer than the work should run. Returns running().
    template <typename Rep, typename Period>
    [[nodiscard]] bool waitFor(std::chrono::duration<Rep, Period> time) {
        std::unique_lock lock(m_mutex);
        m_stopped.wait_for(lock, m_stop, time, [] { return false; });
        return running();
    }

private:
    template <typename, typename...>
    friend class detail::BackgroundWorker;

    BackgroundTask(std::stop_token stop, std::shared_ptr<detail::Handover<T>> handover)
        : m_stop(std::move(stop)), m_handover(std::move(handover)) {}

    std::stop_token m_stop;
    std::shared_ptr<detail::Handover<T>> m_handover;
    std::mutex m_mutex;
    std::condition_variable_any m_stopped;
};

namespace detail {

// The thread and what it runs. The part of the screen keeps it.
template <typename T, typename... Args>
class BackgroundWorker {
public:
    using Work = std::function<void(BackgroundTask<T>&, Args...)>;

    BackgroundWorker(Composer& composer, Work work)
        : m_composer(&composer), m_work(std::move(work)) {
        m_handover->ui = composer.postQueue();
    }

    void start(std::decay_t<Args>... args) {
        if (m_running.value()) {
            return;
        }
        m_running.set(true);
        m_thread = std::jthread([this, ... args = std::move(args)](std::stop_token stop) mutable {
            std::string error;
            try {
                BackgroundTask<T> task(std::move(stop), m_handover);
                m_work(task, std::forward<Args>(args)...);
            } catch (...) {
                error = "background work threw: " + describeException(std::current_exception());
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
    void stop() { m_thread.request_stop(); }

    const State<T>& shown() const { return m_handover->shown; }
    const State<bool>& running() const { return m_running; }

private:
    Composer* m_composer;
    Work m_work;
    std::shared_ptr<Handover<T>> m_handover = std::make_shared<Handover<T>>();
    State<bool> m_running;
    std::jthread m_thread; // the last member: it ends before the others go
};

} // namespace detail

// Work in the background, seen from the screen. A copy means the same work, so
// capture it by value. The work belongs to the part of the screen that made it, and
// ends with it; a handle that lives longer keeps only the last value.
//
// Only for the UI thread, like a State.
template <typename T, typename... Args>
class Background {
public:
    explicit Background(const std::shared_ptr<detail::BackgroundWorker<T, Args...>>& worker)
        : m_worker(worker), m_shown(worker->shown()), m_running(worker->running()) {}

    // The newest published value, T{} before the first one. Good until the next frame.
    [[nodiscard]] const T& value() const { return m_shown.value(); }
    [[nodiscard]] bool running() const { return m_running.value(); }

    // Runs the work with these arguments, copied for the thread. Does nothing while
    // it is running.
    void start(std::decay_t<Args>... args) const {
        const Composer* composer = detail::tlsCurrentComposer;
        if (composer && composer->activeGroupId() >= 0) {
            throw std::logic_error("miune: start() while a section is built would run the work "
                                   "again and again. Call it in an action, or use "
                                   "runInBackground().");
        }
        if (const auto worker = m_worker.lock()) {
            worker->start(std::move(args)...);
        }
    }
    // Asks the work to end. running() stays true until it has.
    void stop() const {
        if (const auto worker = m_worker.lock()) {
            worker->stop();
        }
    }

private:
    std::weak_ptr<detail::BackgroundWorker<T, Args...>> m_worker;
    State<T> m_shown;
    State<bool> m_running;
};

namespace detail {

template <typename Work>
struct BackgroundTypes {
    static constexpr bool valid = false;
};
template <typename T, typename... Args>
struct BackgroundTypes<std::function<void(BackgroundTask<T>&, Args...)>> {
    static constexpr bool valid = true;
    static constexpr bool noArguments = sizeof...(Args) == 0;
    static constexpr bool ownsArguments = (!borrowsData<std::decay_t<Args>> && ...);
    static constexpr bool sharesArguments =
        ((std::is_lvalue_reference_v<Args> && !std::is_const_v<std::remove_reference_t<Args>>) ||
         ...);
    static constexpr bool ownsResult = !borrowsData<T>;
    using Worker = BackgroundWorker<T, Args...>;
    using Handle = Background<T, Args...>;
};

template <typename F>
concept KnownFunction = requires(F work) { std::function{std::move(work)}; };

template <typename F>
consteval auto backgroundTypes() {
    if constexpr (KnownFunction<F>) {
        return BackgroundTypes<decltype(std::function{std::declval<F>()})>{};
    } else {
        return BackgroundTypes<void>{};
    }
}

template <typename F>
constexpr void checkBackgroundWork() {
    using Types = decltype(backgroundTypes<F>());
    static_assert(Types::valid,
                  "miune: work in the background is a function that returns nothing and takes "
                  "BackgroundTask<Result>& first: void Measure(BackgroundTask<Reading>& task).");
    if constexpr (Types::valid) {
        static_assert(Types::ownsArguments && Types::ownsResult,
                      "miune: this type only points at data that something else owns, which may be "
                      "gone while the thread runs. Use a type that holds the data, such as "
                      "std::string.");
        static_assert(!Types::sharesArguments,
                      "miune: the thread gets its own copy of each argument. Take it by value or "
                      "as const&, and show results with task.publish().");
    }
}

// The worker of this place in the section, made on the first run.
template <typename F>
auto& keepWorker(F&& work, bool start) {
    using Worker = typename decltype(backgroundTypes<std::decay_t<F>>())::Worker;
    Composer& composer = *tlsCurrentComposer;
    return composer.keep<std::shared_ptr<Worker>>([&] {
        auto worker = std::make_shared<Worker>(composer, std::forward<F>(work));
        if constexpr (requires { worker->start(); }) {
            if (start) {
                worker->start();
            }
        }
        return worker;
    });
}

} // namespace detail

// Runs work on a thread of its own for as long as the part is on the screen. When it
// leaves, the work is asked to end, and the UI thread waits until it has.
template <typename F>
[[nodiscard]] auto runInBackground(F&& work) {
    using Types = decltype(detail::backgroundTypes<std::decay_t<F>>());
    detail::checkBackgroundWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        static_assert(Types::noArguments,
                      "miune: runInBackground starts the work itself and has no arguments for it. "
                      "Use backgroundJob() and start(arguments).");
        return typename Types::Handle(detail::keepWorker(std::forward<F>(work), true));
    }
}

// Work that waits for start(), such as in a button's action. It can run again after it
// has ended, and ends with the part of the screen.
template <typename F>
[[nodiscard]] auto backgroundJob(F&& work) {
    using Types = decltype(detail::backgroundTypes<std::decay_t<F>>());
    detail::checkBackgroundWork<std::decay_t<F>>();
    if constexpr (Types::valid) {
        return typename Types::Handle(detail::keepWorker(std::forward<F>(work), false));
    }
}

} // namespace v1
} // namespace miune
