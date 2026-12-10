// Miune — headless tests for LaunchedEffect coroutines (effect.hpp).
//
// Verifies the Compose-style semantics with a deterministic virtual clock:
//   - delay() fires only after the deadline (driven by Composer::runEffects)
//   - State keys are compared by value and subscribe the effect group
//   - key changes cancel and restart the coroutine
//   - removing a composable from the tree cancels its effect
//   - withFrameNanos() resumes on the next frame
//   - effects that complete synchronously are cleaned up safely

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/effect.hpp"
#include "miune/core/element.hpp"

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
    State<int> n = mutableStateOf(0);
    Composer comp(elementRoot([n]() -> Element {
        LaunchedEffect(0, [n]() mutable -> Effect {
            while (true) {
                co_await delay(50);
                n = n + 1;
            }
        });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)n == 0);                  // suspended at the first delay
    comp.runEffects(10);
    comp.update();
    CHECK((int)n == 0);                  // deadline (50) not reached
    comp.runEffects(49);
    comp.update();
    CHECK((int)n == 0);
    comp.runEffects(50);
    comp.update();
    CHECK((int)n == 1);                  // deadline hit
    comp.runEffects(100);
    comp.update();
    CHECK((int)n == 2);                  // loops: next deadline is 100
    comp.runEffects(150);
    comp.update();
    CHECK((int)n == 3);
}

// A State key is compared by value and subscribed: changing it restarts the
// effect; keeping it the same does not.
static void test_key_restart() {
    State<int> sel = mutableStateOf(0);
    State<int> runs = mutableStateOf(0);
    Composer comp(elementRoot([sel, runs]() -> Element {
        LaunchedEffect(sel, [runs]() mutable -> Effect {   // key is a State<int>
            runs = runs + 1;
            co_await delay(1000000);   // never resumes in this test
        });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)runs == 1);               // first launch
    sel = 1;
    comp.update();                       // key changed → restart
    CHECK((int)runs == 2);
    sel = 1;
    comp.update();                       // same value → no restart
    CHECK((int)runs == 2);
}

// Removing the composable from the tree cancels its effect: a pending delay
// must never fire afterwards.
static void test_cancel_on_remove() {
    State<bool> show = mutableStateOf(true);
    State<int> fired = mutableStateOf(0);
    Composer comp(elementRoot([show, fired]() -> Element {
        if (show) LaunchedEffect(0, [fired]() mutable -> Effect {
            co_await delay(100);
            fired = 1;
        });
        return Column(Text("x"));
    }));
    comp.update();
    comp.runEffects(200);
    comp.update();
    CHECK((int)fired == 1);              // ran while composed
    fired = 0;
    show = false;
    comp.update();                       // section recomposes without the effect
    comp.runEffects(400);
    comp.update();
    CHECK((int)fired == 0);              // cancelled — nothing fires
}

// Re-entering composition creates a fresh effect group, so the effect runs
// again even with the same key.
static void test_reenable_relaunches() {
    State<bool> show = mutableStateOf(true);
    State<int> runs = mutableStateOf(0);
    Composer comp(elementRoot([show, runs]() -> Element {
        if (show) LaunchedEffect(0, [runs]() mutable -> Effect {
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

// withFrameNanos resumes on the next runEffects call with the frame time.
static void test_frame_waiter() {
    State<long long> t = mutableStateOf(0LL);
    Composer comp(elementRoot([t]() -> Element {
        LaunchedEffect(0, [t]() mutable -> Effect {
            long long ns = co_await withFrameNanos();
            t = ns;
        });
        return Column(Text("x"));
    }));
    comp.update();                       // suspends at withFrameNanos
    CHECK(t == 0LL);
    comp.runEffects(1234);
    comp.update();
    CHECK(t == 1234LL * 1000000LL);      // frame time in nanoseconds
}

// withFrameMillis returns the frame time in milliseconds, not nanoseconds.
static void test_frame_waiter_millis() {
    State<long long> t = mutableStateOf(0LL);
    Composer comp(elementRoot([t]() -> Element {
        LaunchedEffect(0, [t]() mutable -> Effect {
            long long ms = co_await withFrameMillis();
            t = ms;
        });
        return Column(Text("x"));
    }));
    comp.update();                       // suspends at withFrameMillis
    CHECK(t == 0LL);
    comp.runEffects(5678);
    comp.update();
    CHECK(t == 5678LL);                  // milliseconds, not * 1000000
}

// A state read AFTER a LaunchedEffect in the same composable must still be
// tracked: writing it recomposes the composable. (Regression: the nested
// effect group's runGroupBody used to null the TLS composer, so later reads
// in the enclosing group were never recorded.)
static void test_read_after_effect_recomposes() {
    State<float> p = mutableStateOf(0.0f);
    State<int> runs = mutableStateOf(0);
    Composer comp(elementRoot([p, runs]() mutable -> Element {
        LaunchedEffect(0, [p]() mutable -> Effect {
            while (true) { co_await delay(1000000); }   // suspend forever
        });
        float v = p;                       // read AFTER the effect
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

// An effect with no awaits completes synchronously and is cleaned up.
static void test_sync_completion() {
    State<int> v = mutableStateOf(0);
    Composer comp(elementRoot([v]() -> Element {
        LaunchedEffect(0, [v]() mutable -> Effect { v = 7; co_return; });
        return Column(Text("x"));
    }));
    comp.update();
    CHECK((int)v == 7);
    comp.update();                       // same key → no relaunch
    CHECK((int)v == 7);
    comp.runEffects(1000);
    comp.update();                       // driving after completion is a no-op
    CHECK((int)v == 7);
}

// An exception inside a LaunchedEffect is reported through the error handler
// instead of std::terminate(): the app stays alive, the effect is dead, and
// later passes do not relaunch or re-throw it.
static void test_effect_throws_reports() {
    State<int> runs = mutableStateOf(0);
    std::vector<std::string> errors;
    Composer comp(elementRoot([runs]() -> Element {
        LaunchedEffect(0, [runs]() mutable -> Effect {
            runs = runs + 1;
            throw std::runtime_error("boom-in-effect");
            co_return;
        });
        return Column(Text("x"));
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.update();
    CHECK((int)runs == 1);               // the body ran up to the throw
    CHECK(errors.size() >= 1);
    CHECK(errors[0].find("boom-in-effect") != std::string::npos);
    CHECK(errors[0].find("LaunchedEffect") != std::string::npos);
    // The app keeps running: later passes must neither throw nor relaunch.
    comp.update();
    CHECK((int)runs == 1);
    comp.runEffects(1000);
    comp.update();
    CHECK((int)runs == 1);
    CHECK(errors.size() >= 1);           // and no new errors were reported
}

// An exception inside a delayed (suspended) effect body — the throw happens
// on resume, not at creation — is reported the same way.
static void test_effect_throws_on_resume() {
    State<int> runs = mutableStateOf(0);
    std::vector<std::string> errors;
    Composer comp(elementRoot([runs]() -> Element {
        LaunchedEffect(0, [runs]() mutable -> Effect {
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
    comp.runEffects(10);
    comp.update();                       // resume → throws inside the machinery
    CHECK((int)runs == 1);
    CHECK(errors.size() >= 1);
    CHECK(errors[0].find("boom-on-resume") != std::string::npos);
    comp.runEffects(200);
    comp.update();                       // dead effect is never resumed again
    CHECK((int)runs == 1);
}

// delay(0) in a loop is always due again: one runEffects call must bound its
// work and return, and the effect keeps running on the next call.
// (Regression: the call never returned and froze the app.)
static void test_zero_delay_loop_returns() {
    int n = 0;
    Composer comp(elementRoot([&n]() -> Element {
        LaunchedEffect(0, [&n]() -> Effect {
            while (true) {
                co_await delay(0);
                ++n;
            }
        });
        return Text("x");
    }));
    comp.update();
    comp.runEffects(1);
    const int first = n;
    CHECK(first > 0);
    comp.runEffects(2);
    CHECK(n > first);
}

// The host arms its timer from nextEffectDeadlineMs(): the earliest pending
// deadline, now for frame waiters, -1 when nothing waits.
static void test_next_effect_deadline() {
    auto show = mutableStateOf(0);
    Composer comp(elementRoot([show]() -> Element {
        if (show.get() >= 1) LaunchedEffect(0, []() -> Effect {
            co_await delay(500);
        });
        if (show.get() >= 2) LaunchedEffect(0, []() -> Effect {
            co_await delay(30);
            co_await withFrameMillis();
        });
        return Text("x");
    }));
    comp.runEffects(1000);
    comp.update();
    CHECK(comp.nextEffectDeadlineMs() == -1);     // no effects: stay idle
    show = 1;
    comp.update();
    CHECK(comp.nextEffectDeadlineMs() == 1500);
    show = 2;
    comp.update();
    CHECK(comp.nextEffectDeadlineMs() == 1030);   // the earliest one wins
    comp.runEffects(1030);
    CHECK(comp.nextEffectDeadlineMs() == 1030);   // frame waiter: due now
    comp.runEffects(1040);
    CHECK(comp.nextEffectDeadlineMs() == 1500);
    show = 0;
    comp.update();
    CHECK(comp.nextEffectDeadlineMs() == -1);     // cancelled with its section
}

int main() {
    test_delay_loop();
    test_key_restart();
    test_cancel_on_remove();
    test_reenable_relaunches();
    test_frame_waiter();
    test_frame_waiter_millis();
    test_read_after_effect_recomposes();
    test_sync_completion();
    test_effect_throws_reports();
    test_effect_throws_on_resume();
    test_zero_delay_loop_returns();
    test_next_effect_deadline();
    std::printf("Effect tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
