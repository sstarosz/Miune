// Miune - tests for work in the background: runInBackground and backgroundJob.
// Also worth running with -fsanitize=thread.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/background.hpp"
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

void NoArguments(BackgroundTask<int>&) {}
void TwoArguments(BackgroundTask<int>&, std::string, const std::vector<int>&) {}

static_assert(std::is_same_v<decltype(runInBackground(NoArguments)), Background<int>>);
static_assert(std::is_same_v<decltype(backgroundJob(TwoArguments)),
                             Background<int, std::string, const std::vector<int>&>>);
static_assert(std::is_same_v<decltype(std::declval<Background<std::string>>().value()),
                             const std::string&>);

// What does not compile, seen from the checks.
template <typename F>
using Types = decltype(detail::backgroundTypes<F>());
static_assert(!Types<void (*)()>::valid);
static_assert(!Types<void (*)(int)>::valid);
static_assert(!Types<int (*)(BackgroundTask<int>&)>::valid);
static_assert(!Types<void (*)(BackgroundTask<int>&, std::string_view)>::ownsArguments);
static_assert(!Types<void (*)(BackgroundTask<const char*>&)>::ownsResult);
static_assert(Types<void (*)(BackgroundTask<int>&, std::vector<int>&)>::sharesArguments);
static_assert(!Types<void (*)(BackgroundTask<int>&, const std::vector<int>&)>::sharesArguments);

// ---- runInBackground ----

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

void PublishHundred(BackgroundTask<Samples>& task) {
    Samples samples;
    while (samples.count < 100 && task.running()) {
        ++samples.count;
        task.publish(samples);
    }
}

void test_shows_the_newest_without_a_copy() {
    Samples::copies = 0;
    int inAction = 0;
    test::Scene scene(elementRoot([&inAction] {
        const auto samples = runInBackground(PublishHundred);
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
        const auto work = runInBackground([&runs](BackgroundTask<int>&) { ++runs; });
        return Button((work.running() ? "running " : "ended ") + std::to_string(count),
                      [count] { count = count + 1; });
    }));
    CHECK(framesUntil(scene, [&] { return shows(scene, "ended 0"); }));
    scene.clickText("ended 0");
    scene.frame();
    CHECK(shows(scene, "ended 1"));
    CHECK(runs == 1);
}

void WaitForever(BackgroundTask<int>& task) {
    task.publish(1);
    while (task.waitFor(1h)) {
    }
}

// The part leaves the screen while the work waits: it ends at once, and the thread
// uses nothing that the part kept before it any more.
void test_ends_with_the_part() {
    struct Engine {
        explicit Engine(std::atomic<bool>& a) : alive(a) { alive = true; }
        ~Engine() { alive = false; }
        std::atomic<bool>& alive;
    };
    std::atomic<bool> alive{false}, ended{false}, aliveAtTheEnd{false};
    std::optional<Background<int>> kept;
    const auto open = mutableStateOf(true);
    test::Scene scene(elementRoot([&, open] {
        return Column(If(open, [&] {
            store<Engine>(alive);
            kept = runInBackground([&](BackgroundTask<int>& task) {
                WaitForever(task);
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
    kept->start();
    kept->stop();
    scene.frame();
    CHECK(!ended);
    CHECK(scene.errors.empty());
}

void test_ends_with_the_window() {
    std::atomic<bool> ended{false};
    test::Scene scene(elementRoot([&ended] {
        const auto work = runInBackground([&ended](BackgroundTask<int>& task) {
            WaitForever(task);
            ended = true;
        });
        return Text(std::to_string(work.value()));
    }));
    scene.composer.close();
    CHECK(ended);
}

// ---- backgroundJob ----

void Export(BackgroundTask<std::string>& task, std::string file, int parts) {
    for (int part = 1; part <= parts && task.running(); ++part) {
        task.publish(file + " " + std::to_string(part));
    }
}

void test_job_waits_for_start_and_runs_again() {
    test::Scene scene(elementRoot([] {
        const auto exporting = backgroundJob(Export);
        return Column(Text("[" + exporting.value() + "]"),
                      Text(exporting.running() ? "running" : "idle"),
                      Button("a", [exporting] { exporting.start("a.csv", 3); }),
                      Button("b", [exporting] { exporting.start("b.csv", 2); }));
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
        const auto job = backgroundJob([&runs](BackgroundTask<int>& task) {
            ++runs;
            WaitForever(task);
        });
        return Column(Text(job.running() ? "running" : "idle"),
                      Button("start", [job] { job.start(); }),
                      Button("stop", [job] { job.stop(); }));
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
        const auto job = backgroundJob([](BackgroundTask<int>& task) {
            task.publish(7);
            throw std::runtime_error("disk full");
        });
        return Column(Text(std::to_string(job.value()) + (job.running() ? " running" : " idle")),
                      Button("start", [job] { job.start(); }));
    }));
    scene.clickText("start");
    CHECK(framesUntil(scene, [&] { return shows(scene, "7 idle"); }));
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.errors.empty() && scene.errors[0] == "background work threw: disk full");
}

void test_start_in_a_section_is_an_error() {
    std::atomic<int> runs{0};
    test::Scene scene(elementRoot([&runs] {
        const auto job = backgroundJob([&runs](BackgroundTask<int>&) { ++runs; });
        job.start();
        return Text("never");
    }));
    CHECK(!scene.errors.empty());
    CHECK(runs == 0);
}

} // namespace

int main() {
    test_shows_the_newest_without_a_copy();
    test_runs_once();
    test_ends_with_the_part();
    test_ends_with_the_window();
    test_job_waits_for_start_and_runs_again();
    test_start_while_running_and_stop();
    test_exception_is_reported();
    test_start_in_a_section_is_an_error();
    std::printf("Background tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
