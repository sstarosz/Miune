// Miune — headless tests for section coroutines (section_coroutine.hpp).
//
// Verifies the Compose-style semantics with a deterministic virtual clock:
//   - delay() fires only after the deadline (driven by Composer::runCoroutines)
//   - State keys are compared by value and subscribe the section
//   - key changes cancel and restart the coroutine
//   - removing a section from the tree cancels its coroutine
//   - withFrameNanos() resumes on the next frame
//   - coroutines that complete synchronously are cleaned up safely

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

// ---------------------------------------------------------------------------
// Minimal test framework (same shape as dsl_tests.cpp)
// ---------------------------------------------------------------------------
struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// delay(50) must not resume before the deadline, then loops every 50ms.
static void test_delay_loop() {
    State<int> n = State(0);
    Composer comp(elementRoot([n]() -> Element {
        startSectionCoroutine([n]() mutable -> SectionCoroutine {
            while (true) {
                co_await delay(50);
                n = n + 1;
            }
        });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)n == 0);                  // suspended at the first delay
    comp.runCoroutines(10);
    comp.update();
    CHECK((int)n == 0);                  // deadline (50) not reached
    comp.runCoroutines(49);
    comp.update();
    CHECK((int)n == 0);
    comp.runCoroutines(50);
    comp.update();
    CHECK((int)n == 1);                  // deadline hit
    comp.runCoroutines(100);
    comp.update();
    CHECK((int)n == 2);                  // loops: next deadline is 100
    comp.runCoroutines(150);
    comp.update();
    CHECK((int)n == 3);
}

static SectionCoroutine Remember(int item, State<std::vector<int>> started) {
    std::vector<int> all = started.copy();
    all.push_back(item);
    started = all;
    co_await delay(10);
    all.push_back(-item);
    started = all;
}

// A State for an int parameter is its value: another value starts the coroutine again. A State
// for a State parameter is the state itself, which the coroutine may write.
static void test_changed_argument_restarts() {
    const State<int> selected(1);
    const State<std::vector<int>> started(std::vector<int>{});
    test::Scene s(elementRoot([selected, started]() -> Element {
        startSectionCoroutine(Remember, selected, started);
        return Text("{}", started.value().size());
    }), 200, 100);
    s.frame();
    CHECK((started.copy() == std::vector<int>{1}));
    selected = 2;
    s.frame();
    CHECK((started.copy() == std::vector<int>{1, 2}));   // the first one never went on
    selected = 2;
    s.advance(20);
    s.frame();
    CHECK((started.copy() == std::vector<int>{1, 2, -2}));
}

// Another state is another argument, also when it holds the same value.
static void test_another_state_restarts() {
    const State<int> a(0);
    const State<int> b(0);
    const State<bool> second(false);
    test::Scene s(elementRoot([a, b, second]() -> Element {
        startSectionCoroutine([](State<int> n) -> SectionCoroutine {
            n = n + 1;
            co_await delay(1000);
        }, second ? b : a);
        return Text("x");
    }), 200, 100);
    s.frame();
    CHECK(a.value() == 1);
    second = true;
    s.frame();
    CHECK(a.value() == 1);
    CHECK(b.value() == 1);
}

// A parameter that is a const reference refers to what the section keeps, not to the argument.
static void test_reference_parameter_stays_valid() {
    std::string seen;
    test::Scene s(elementRoot([&seen]() -> Element {
        startSectionCoroutine([&seen](const std::string& name) -> SectionCoroutine {
            co_await delay(10);
            seen = name;
        }, std::string("a name that is too long for the small buffer"));
        return Text("x");
    }), 200, 100);
    s.frame();
    s.advance(20);
    s.frame();
    CHECK(seen == "a name that is too long for the small buffer");
}

// Two calls of one function next to each other are two coroutines.
static void test_two_calls_of_one_function() {
    const State<std::vector<int>> started(std::vector<int>{});
    test::Scene s(elementRoot([started]() -> Element {
        startSectionCoroutine(Remember, 1, started);
        startSectionCoroutine(Remember, 2, started);
        return Text("x");
    }), 200, 100);
    s.frame();
    s.frame();
    CHECK((started.copy() == std::vector<int>{1, 2}));
}

// Removing the section from the tree cancels its coroutine: a pending delay
// must never fire afterwards.
static void test_cancel_on_remove() {
    State<bool> show = State(true);
    State<int> fired = State(0);
    Composer comp(elementRoot([show, fired]() -> Element {
        if (show) startSectionCoroutine([fired]() mutable -> SectionCoroutine {
            co_await delay(100);
            fired = 1;
        });
        return Column(Text("x"));
    }));
    comp.update();
    comp.runCoroutines(200);
    comp.update();
    CHECK((int)fired == 1);              // ran while composed
    fired = 0;
    show = false;
    comp.update();                       // section recomposes without the coroutine
    comp.runCoroutines(400);
    comp.update();
    CHECK((int)fired == 0);              // cancelled — nothing fires
}

// Re-entering composition creates a fresh coroutine, so it runs
// again even with the same key.
static void test_reenable_relaunches() {
    State<bool> show = State(true);
    State<int> runs = State(0);
    Composer comp(elementRoot([show, runs]() -> Element {
        if (show) startSectionCoroutine([runs]() mutable -> SectionCoroutine {
            runs = runs + 1;
            co_await delay(1000000);
        });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)runs == 1);
    show = false;
    comp.update();
    show = true;
    comp.update();
    CHECK((int)runs == 2);               // left + re-entered → relaunch
}

// withFrameNanos resumes on the next runCoroutines call with the frame time.
static void test_frame_waiter() {
    State<long long> t = State(0LL);
    Composer comp(elementRoot([t]() -> Element {
        startSectionCoroutine([t]() mutable -> SectionCoroutine {
            long long ns = co_await withFrameNanos();
            t = ns;
        });
        return Column(Text("x"));
    }));
    comp.update();                       // suspends at withFrameNanos
    CHECK(t == 0LL);
    comp.runCoroutines(1234);
    comp.update();
    CHECK(t == 1234LL * 1000000LL);      // frame time in nanoseconds
}

// withFrameMillis returns the frame time in milliseconds, not nanoseconds.
static void test_frame_waiter_millis() {
    State<long long> t = State(0LL);
    Composer comp(elementRoot([t]() -> Element {
        startSectionCoroutine([t]() mutable -> SectionCoroutine {
            long long ms = co_await withFrameMillis();
            t = ms;
        });
        return Column(Text("x"));
    }));
    comp.update();                       // suspends at withFrameMillis
    CHECK(t == 0LL);
    comp.runCoroutines(5678);
    comp.update();
    CHECK(t == 5678LL);                  // milliseconds, not * 1000000
}

// A state read AFTER a startSectionCoroutine in the same section must still be
// tracked: writing it recomposes the section.
static void test_read_after_coroutine_recomposes() {
    State<float> p = State(0.0f);
    State<int> runs = State(0);
    Composer comp(elementRoot([p, runs]() mutable -> Element {
        startSectionCoroutine([p]() mutable -> SectionCoroutine {
            while (true) { co_await delay(1000000); }   // suspend forever
        });
        float v = p;                       // read AFTER the coroutine
        runs = runs + 1;
        return Column(Text(std::to_string((int)(v * 100.f))));
    }));
    comp.update();
    CHECK((int)runs == 1);
    p = 0.5f;
    comp.update();
    CHECK((int)runs == 2);                 // recomposed because of p
    comp.update();
    CHECK((int)runs == 2);                 // and not spuriously after that
}

// A coroutine with no awaits completes synchronously and is cleaned up.
static void test_sync_completion() {
    State<int> v = State(0);
    Composer comp(elementRoot([v]() -> Element {
        startSectionCoroutine([v]() mutable -> SectionCoroutine { v = 7; co_return; });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)v == 7);
    comp.update();                       // same key → no relaunch
    CHECK((int)v == 7);
    comp.runCoroutines(1000);
    comp.update();                       // driving after completion is a no-op
    CHECK((int)v == 7);
}

// An exception inside a startSectionCoroutine is reported through the error handler
// instead of std::terminate(): the app stays alive, the coroutine is dead, and
// later passes do not relaunch or re-throw it.
static void test_coroutine_throws_reports() {
    State<int> runs = State(0);
    std::vector<std::string> errors;
    Composer comp(elementRoot([runs]() -> Element {
        startSectionCoroutine([runs]() mutable -> SectionCoroutine {
            runs = runs + 1;
            throw std::runtime_error("boom-in-coroutine");
            co_return;
        });
        return Column(Text("x"));
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.update();
    CHECK((int)runs == 1);               // the body ran up to the throw
    CHECK(errors.size() >= 1);
    CHECK(errors[0].find("boom-in-coroutine") != std::string::npos);
    CHECK(errors[0].find("section coroutine") != std::string::npos);
    // The app keeps running: later passes must neither throw nor relaunch.
    comp.update();
    CHECK((int)runs == 1);
    comp.runCoroutines(1000);
    comp.update();
    CHECK((int)runs == 1);
    CHECK(errors.size() >= 1);           // and no new errors were reported
}

// An exception inside a delayed (suspended) coroutine body — the throw happens
// on resume, not at creation — is reported the same way.
static void test_coroutine_throws_on_resume() {
    State<int> runs = State(0);
    std::vector<std::string> errors;
    Composer comp(elementRoot([runs]() -> Element {
        startSectionCoroutine([runs]() mutable -> SectionCoroutine {
            co_await delay(10);
            runs = runs + 1;
            throw std::runtime_error("boom-on-resume");
            co_return;
        });
        return Column(Text("x"));
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.update();
    CHECK((int)runs == 0);               // suspended at the delay
    comp.runCoroutines(10);
    comp.update();                       // resume → throws inside the machinery
    CHECK((int)runs == 1);
    CHECK(errors.size() >= 1);
    CHECK(errors[0].find("boom-on-resume") != std::string::npos);
    comp.runCoroutines(200);
    comp.update();                       // dead coroutine is never resumed again
    CHECK((int)runs == 1);
}

// delay(0) in a loop is always due again: one runCoroutines call must bound its
// work and return, and the coroutine keeps running on the next call.
// (Regression: the call never returned and froze the app.)
static void test_zero_delay_loop_returns() {
    int n = 0;
    Composer comp(elementRoot([&n]() -> Element {
        startSectionCoroutine([&n]() -> SectionCoroutine {
            while (true) {
                co_await delay(0);
                ++n;
            }
        });
        return Text("x");
    }));
    comp.update();
    comp.runCoroutines(1);
    const int first = n;
    CHECK(first > 0);
    comp.runCoroutines(2);
    CHECK(n > first);
}

// The host arms its timer from nextCoroutineDeadlineMs(): the earliest pending
// deadline, now for frame waiters, -1 when nothing waits.
static void test_next_coroutine_deadline() {
    auto show = State(0);
    Composer comp(elementRoot([show]() -> Element {
        if (show.value() >= 1) startSectionCoroutine([]() -> SectionCoroutine {
            co_await delay(500);
        });
        if (show.value() >= 2) startSectionCoroutine([]() -> SectionCoroutine {
            co_await delay(30);
            co_await withFrameMillis();
        });
        return Text("x");
    }));
    comp.runCoroutines(1000);
    comp.update();
    CHECK(comp.nextCoroutineDeadlineMs() == -1);     // no coroutines: stay idle
    show = 1;
    comp.update();
    CHECK(comp.nextCoroutineDeadlineMs() == 1500);
    show = 2;
    comp.update();
    CHECK(comp.nextCoroutineDeadlineMs() == 1030);   // the earliest one wins
    comp.runCoroutines(1030);
    CHECK(comp.nextCoroutineDeadlineMs() == 1030);   // frame waiter: due now
    comp.runCoroutines(1040);
    CHECK(comp.nextCoroutineDeadlineMs() == 1500);
    show = 0;
    comp.update();
    CHECK(comp.nextCoroutineDeadlineMs() == -1);     // cancelled with its section
}

// A coroutine in an `if` starts and ends on its own: the coroutines and the sections after it
// go on, and keep what they have.
static Element CoroutineCounter() {
    const auto count = watch(0);
    return Box(Modifier{}.clickable([count] { count = count + 1; }), Text("count {}", count));
}

static void test_coroutine_in_an_if() {
    int blinks = 0, clocks = 0;
    const State<bool> blinking{false};
    test::Scene s(elementRoot([&, blinking]() -> Element {
        if (blinking) {
            startSectionCoroutine([&]() -> SectionCoroutine {
                while (true) {
                    ++blinks;
                    co_await delay(10);
                }
            });
        }
        startSectionCoroutine([&]() -> SectionCoroutine {
            ++clocks;
            co_await delay(100000);
        });
        return Column(CoroutineCounter);
    }));
    CHECK(s.clickText("count 0"));
    s.frame();
    CHECK(s.canvas.findText("count 1"));
    CHECK(blinks == 0 && clocks == 1);

    blinking = true;
    s.frame();
    CHECK(blinks == 1 && clocks == 1);
    CHECK(s.canvas.findText("count 1"));

    blinking = false;
    s.frame();
    s.advance(50);
    CHECK(blinks == 1 && clocks == 1);   // stopped
    CHECK(s.canvas.findText("count 1"));
}

// The same call twice in one run: nothing tells the two coroutines apart.
static void test_coroutine_in_a_loop_is_an_error() {
    std::vector<std::string> errors;
    Composer comp(elementRoot([]() -> Element {
        for (int i = 0; i < 2; ++i) {
            startSectionCoroutine([]() -> SectionCoroutine { co_await delay(10); });
        }
        return Text("x");
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    try {
        comp.update();
    } catch (const std::exception& e) {
        errors.push_back(e.what());
    }
    CHECK(!errors.empty() && errors[0].contains("ran twice"));
}

// What the block reads before its first co_await does not redraw the section.
static void test_block_reads_do_not_redraw() {
    int runs = 0;
    const State<int> count{0};
    Composer comp(elementRoot([&runs, count]() -> Element {
        ++runs;
        startSectionCoroutine([count]() -> SectionCoroutine {
            while (count.value() < 100) {
                co_await delay(10);
            }
        });
        return Text("x");
    }));
    comp.update();
    count = 1;
    comp.update();
    CHECK(runs == 1);
}

// A coroutine ends before the objects that its section made first, which it may use.
static void test_coroutine_ends_before_what_it_uses() {
    std::vector<std::string> ended;
    struct Note {
        std::vector<std::string>* to;
        std::string name;
        Note(std::vector<std::string>* to_, std::string name_) : to(to_), name(std::move(name_)) {}
        ~Note() { to->push_back(name); }
    };
    {
        Composer comp(elementRoot([&ended]() -> Element {
            keep<Note>(&ended, "engine");
            startSectionCoroutine([&ended]() -> SectionCoroutine {
                const Note note(&ended, "coroutine");
                co_await delay(10);
            });
            return Text("x");
        }));
        comp.update();
    }
    CHECK((ended == std::vector<std::string>{"coroutine", "engine"}));
}

int main() {
    test_delay_loop();
    test_changed_argument_restarts();
    test_another_state_restarts();
    test_reference_parameter_stays_valid();
    test_two_calls_of_one_function();
    test_cancel_on_remove();
    test_reenable_relaunches();
    test_frame_waiter();
    test_frame_waiter_millis();
    test_read_after_coroutine_recomposes();
    test_sync_completion();
    test_coroutine_throws_reports();
    test_coroutine_throws_on_resume();
    test_zero_delay_loop_returns();
    test_next_coroutine_deadline();
    test_coroutine_in_an_if();
    test_coroutine_in_a_loop_is_an_error();
    test_block_reads_do_not_redraw();
    test_coroutine_ends_before_what_it_uses();
    std::printf("Coroutine tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
