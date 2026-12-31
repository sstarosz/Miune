// Miune - tests for section threads: startSectionThread and prepareSectionThread.
// Also worth running with -fsanitize=thread.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/section_thread.hpp"
#include "miune/core/element.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using namespace std::chrono_literals;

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

// Runs frames until done() holds, for at most ten seconds.
bool framesUntil(test::Scene& scene, const std::function<bool()>& done) {
    for (int i = 0; i < 10000; ++i) {
        scene.frame();
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(1ms);
    }
    return false;
}

bool shows(const test::Scene& scene, std::string_view text) {
    return scene.canvas.findText(text) != nullptr;
}

// ---- the types ----

void NoArguments(WorkerThread<int>&) {}
void TwoArguments(WorkerThread<int>&, std::string, const std::vector<int>&) {}

[[maybe_unused]] Element Handles() {
    static_assert(std::is_same_v<decltype(startSectionThread(NoArguments)), SectionThread<int>>);
    static_assert(std::is_same_v<decltype(prepareSectionThread(TwoArguments)),
                                 SectionThread<int, std::string, const std::vector<int>&>>);
    return Text("types");
}
static_assert(std::is_same_v<decltype(std::declval<SectionThread<std::string>>().value()),
                             const std::string&>);

// A thread that shows nothing has no value().
void ShowsNothing(WorkerThread<>&) {}
void SavesFile(WorkerThread<>&, std::string) {}
[[maybe_unused]] Element HandlesWithoutValue() {
    startSectionThread(ShowsNothing);   // no warning about an unused result
    static_assert(std::is_same_v<decltype(startSectionThread(ShowsNothing)), SectionThread<>>);
    static_assert(std::is_same_v<decltype(prepareSectionThread(SavesFile)),
                                 SectionThread<void, std::string>>);
    return Text("types");
}
template <typename Thread>
concept HasValue = requires(const Thread& thread) { thread.value(); };
static_assert(HasValue<SectionThread<int>> && !HasValue<SectionThread<>>);
template <typename Worker>
concept CanPublish = requires(Worker& worker) { worker.publish(1); };
static_assert(CanPublish<WorkerThread<int>> && !CanPublish<WorkerThread<>>);

// What does not compile, seen from the checks.
template <typename F>
using Types = decltype(detail::sectionThreadTypes<F>());
static_assert(!Types<void (*)()>::valid);
static_assert(!Types<void (*)(int)>::valid);
static_assert(!Types<int (*)(WorkerThread<int>&)>::valid);
static_assert(!Types<void (*)(WorkerThread<int>&, std::string_view)>::ownsArguments);
static_assert(!Types<void (*)(WorkerThread<const char*>&)>::ownsResult);
static_assert(Types<void (*)(WorkerThread<int>&, std::vector<int>&)>::sharesArguments);
static_assert(!Types<void (*)(WorkerThread<int>&, const std::vector<int>&)>::sharesArguments);

// ---- startSectionThread ----

// Counts its copies.
struct Samples {
    Samples() = default;
    Samples(const Samples& other) : count(other.count) { ++copies; }
    Samples& operator=(const Samples& other) {
        count = other.count;
        ++copies;
        return *this;
    }
    Samples(Samples&&) = default;
    Samples& operator=(Samples&&) = default;

    int count = 0;
    static inline std::atomic<int> copies{0};
};

void PublishHundred(WorkerThread<Samples>& worker) {
    Samples samples;
    while (samples.count < 100 && worker.running()) {
        ++samples.count;
        worker.publish(samples);
    }
}

void test_shows_the_newest_without_a_copy() {
    Samples::copies = 0;
    int inAction = 0;
    test::Scene scene(elementRoot([&inAction] {
        const auto samples = startSectionThread(PublishHundred);
        return Column(Text(std::to_string(samples.value().count) + " samples"),
                      Button("read", [samples, &inAction] { inAction = samples.value().count; }));
    }));
    CHECK(framesUntil(scene, [&] { return shows(scene, "100 samples"); }));
    scene.clickText("read");
    CHECK(inAction == 100);
    CHECK(Samples::copies == 100);   // those of publish(samples)
    CHECK(scene.errors.empty());
}

void test_runs_once() {
    std::atomic<int> runs{0};
    test::Scene scene(elementRoot([&runs] {
        const auto count = watch(0);
        const auto work = startSectionThread([&runs](WorkerThread<int>&) { ++runs; });
        return Button((work.running() ? "running " : "ended ") + std::to_string(count),
                      [count] { count = count + 1; });
    }));
    CHECK(framesUntil(scene, [&] { return shows(scene, "ended 0"); }));
    scene.clickText("ended 0");
    scene.frame();
    CHECK(shows(scene, "ended 1"));
    CHECK(runs == 1);
}

void WaitForever(WorkerThread<int>& worker) {
    worker.publish(1);
    while (worker.waitFor(1h)) {
    }
}

// The section leaves the screen while the work waits: it ends at once, and the thread
// uses nothing that the section kept before it any more.
void test_ends_with_the_section() {
    struct Engine {
        explicit Engine(std::atomic<bool>& a) : alive(a) { alive = true; }
        ~Engine() { alive = false; }
        std::atomic<bool>& alive;
    };
    std::atomic<bool> alive{false}, ended{false}, aliveAtTheEnd{false};
    std::optional<SectionThread<int>> kept;
    const auto open = State(true);
    test::Scene scene(elementRoot([&, open] {
        return Column(If(open, [&] {
            keep<Engine>(alive);
            kept = startSectionThread([&](WorkerThread<int>& worker) {
                WaitForever(worker);
                aliveAtTheEnd = alive.load();
                ended = true;
            });
            return Text(std::to_string(kept->value()));
        }));
    }));
    CHECK(framesUntil(scene, [&] { return shows(scene, "1"); }));
    CHECK(!ended);
    open.set(false);
    scene.frame();
    CHECK(ended);
    CHECK(aliveAtTheEnd);
    CHECK(!alive);
    // A handle that lives longer keeps the last value, and starts nothing.
    CHECK(kept->value() == 1);
    ended = false;
    kept->startThread();
    kept->requestStop();
    scene.frame();
    CHECK(!ended);
    CHECK(scene.errors.empty());
}

void test_ends_with_the_window() {
    std::atomic<bool> ended{false};
    test::Scene scene(elementRoot([&ended] {
        const auto work = startSectionThread([&ended](WorkerThread<int>& worker) {
            WaitForever(worker);
            ended = true;
        });
        return Text(std::to_string(work.value()));
    }));
    scene.composer.close();
    CHECK(ended);
}

// A function that does not look whether to return holds up the window, which is reported.
void test_a_long_wait_at_the_end_is_reported() {
    std::atomic<bool> started{false};
    test::Scene scene(elementRoot([&started] {
        const auto work = startSectionThread([&started](WorkerThread<int>&) {
            started = true;
            std::this_thread::sleep_for(300ms);
        });
        return Text(std::to_string(work.value()));
    }));
    CHECK(framesUntil(scene, [&] { return started.load(); }));
    scene.composer.close();
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.errors.empty() && scene.errors[0].find("stood still") != std::string::npos);
}

// ---- prepareSectionThread ----

void Export(WorkerThread<std::string>& worker, std::string file, int parts) {
    for (int part = 1; part <= parts && worker.running(); ++part) {
        worker.publish(file + " " + std::to_string(part));
    }
}

void test_job_waits_for_start_and_runs_again() {
    test::Scene scene(elementRoot([] {
        const auto exporting = prepareSectionThread(Export);
        return Column(Text("[" + exporting.value() + "]"),
                      Text(exporting.running() ? "running" : "idle"),
                      Button("a", [exporting] { exporting.startThread("a.csv", 3); }),
                      Button("b", [exporting] { exporting.startThread("b.csv", 2); }));
    }));
    scene.frame();
    CHECK(shows(scene, "[]"));
    CHECK(shows(scene, "idle"));
    scene.clickText("a");
    scene.frame();
    CHECK(framesUntil(scene, [&] { return shows(scene, "[a.csv 3]") && shows(scene, "idle"); }));
    scene.clickText("b");
    CHECK(framesUntil(scene, [&] { return shows(scene, "[b.csv 2]") && shows(scene, "idle"); }));
    CHECK(scene.errors.empty());
}

void test_start_while_running_and_stop() {
    std::atomic<int> runs{0};
    test::Scene scene(elementRoot([&runs] {
        const auto job = prepareSectionThread([&runs](WorkerThread<int>& worker) {
            ++runs;
            WaitForever(worker);
        });
        return Column(Text(job.running() ? "running" : "idle"),
                      Button("start", [job] { job.startThread(); }),
                      Button("stop", [job] { job.requestStop(); }));
    }));
    scene.clickText("start");
    scene.clickText("start");
    CHECK(framesUntil(scene, [&] { return runs == 1; }));
    CHECK(shows(scene, "running"));
    scene.clickText("stop");
    CHECK(framesUntil(scene, [&] { return shows(scene, "idle"); }));
    CHECK(runs == 1);
}

void test_exception_is_reported() {
    test::Scene scene(elementRoot([] {
        const auto job = prepareSectionThread([](WorkerThread<int>& worker) {
            worker.publish(7);
            throw std::runtime_error("disk full");
        });
        return Column(Text(std::to_string(job.value()) + (job.running() ? " running" : " idle")),
                      Button("start", [job] { job.startThread(); }));
    }));
    scene.clickText("start");
    CHECK(framesUntil(scene, [&] { return shows(scene, "7 idle"); }));
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.errors.empty() && scene.errors[0] == "a section thread threw: disk full");
}

void test_start_in_a_section_is_an_error() {
    std::atomic<int> runs{0};
    test::Scene scene(elementRoot([&runs] {
        const auto job = prepareSectionThread([&runs](WorkerThread<int>&) { ++runs; });
        job.startThread();
        return Text("never");
    }));
    CHECK(!scene.errors.empty());
    CHECK(runs == 0);
}

// ---- WorkerThread<> and stopToken() ----

// Waits on its own condition, with no time limit.
struct Engine {
    void run(std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (changed.wait(lock, stop, [this] { return work > 0; })) {
            --work;
            ++done;
        }
        ended = true;
    }
    void add() {
        {
            const std::lock_guard lock(mutex);
            ++work;
        }
        changed.notify_one();
    }

    std::mutex mutex;
    std::condition_variable_any changed;
    int work = 0;
    std::atomic<int> done{0};
    std::atomic<bool> ended{false};
};

void test_stop_token_ends_a_wait_of_the_app() {
    Engine engine;
    const auto open = State(true);
    test::Scene scene(elementRoot([&engine, open] {
        return If(open, [&engine] {
            startSectionThread([&engine](WorkerThread<>& worker) {
                engine.run(worker.stopToken());
            });
            return Text("open");
        });
    }));
    engine.add();
    CHECK(framesUntil(scene, [&] { return engine.done == 1; }));
    CHECK(!engine.ended);
    open.set(false);
    scene.frame();
    CHECK(engine.ended);
    CHECK(scene.errors.empty());
}

// The parts that every worker has can go into a function for any of them.
bool waitABit(WorkerThread<>& worker) { return worker.waitFor(1ms); }

void test_thread_that_shows_nothing_runs_again() {
    std::atomic<int> saved{0};
    test::Scene scene(elementRoot([&saved] {
        const auto saving = prepareSectionThread([&saved](WorkerThread<>& worker, int number) {
            if (waitABit(worker)) {
                saved += number;
            }
            if (number == 2) {
                throw std::runtime_error("disk full");
            }
        });
        return Column(Text(saving.running() ? "saving" : "idle"),
                      Button("one", [saving] { saving.startThread(1); }),
                      Button("two", [saving] { saving.startThread(2); }));
    }));
    scene.clickText("one");
    CHECK(framesUntil(scene, [&] { return saved == 1 && shows(scene, "idle"); }));
    scene.clickText("two");
    CHECK(framesUntil(scene, [&] { return saved == 3 && shows(scene, "idle"); }));
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.errors.empty() && scene.errors[0] == "a section thread threw: disk full");
}

void test_a_worker_with_a_result_is_a_worker() {
    test::Scene scene(elementRoot([] {
        const auto count = startSectionThread([](WorkerThread<int>& worker) {
            if (waitABit(worker) && !worker.stopToken().stop_requested()) {
                worker.publish(4);
            }
        });
        return Text(std::to_string(count.value()));
    }));
    CHECK(framesUntil(scene, [&] { return shows(scene, "4"); }));
}

// A thread in an `if` ends when the `if` turns off.
void test_thread_in_an_if() {
    const auto measuring = State(false);
    std::atomic<int> started{0};
    std::atomic<int> ended{0};
    test::Scene scene(elementRoot([&, measuring] {
        if (measuring.value()) {
            (void)startSectionThread([&](WorkerThread<int>& thread) {
                ++started;
                while (thread.running()) {
                    std::this_thread::yield();
                }
                ++ended;
            });
        }
        return Text(std::to_string(watch(5)));
    }));
    measuring = true;
    scene.frame();
    while (started == 0) {
        std::this_thread::yield();
    }
    CHECK(ended == 0);
    measuring = false;
    scene.frame();
    CHECK(ended == 1);
    CHECK(scene.canvas.findText("5") != nullptr);
    CHECK(scene.errors.empty());
}

} // namespace

int main() {
    test_shows_the_newest_without_a_copy();
    test_runs_once();
    test_ends_with_the_section();
    test_ends_with_the_window();
    test_a_long_wait_at_the_end_is_reported();
    test_job_waits_for_start_and_runs_again();
    test_start_while_running_and_stop();
    test_exception_is_reported();
    test_start_in_a_section_is_an_error();
    test_stop_token_ends_a_wait_of_the_app();
    test_thread_that_shows_nothing_runs_again();
    test_a_worker_with_a_result_is_a_worker();
    test_thread_in_an_if();
    std::printf("Section thread tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
