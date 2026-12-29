// Miune: headless tests for Composer::post and CrossThreadState, with real threads.
// The host is played by the test: it runs runPosted() and update() itself.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "miune/miune.hpp"

using namespace miune;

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

static void test_post_order_and_errors() {
    Composer comp(elementRoot([]() -> Element { return Text("x"); }));
    std::string errors;
    comp.setErrorHandler([&](const std::string& e) { errors += e; });
    CHECK(!comp.runPosted());

    std::string ran;
    comp.post([&] { ran += "a"; });
    comp.post([&] {
        ran += "b";
        comp.post([&] { ran += "d"; });   // waits for the next call
    });
    comp.post([] { throw std::runtime_error("boom"); });
    comp.post(nullptr);
    comp.post([&] { ran += "c"; });
    CHECK(ran.empty());
    CHECK(comp.runPosted());
    CHECK(ran == "abc");
    CHECK(errors.find("boom") != std::string::npos);
    CHECK(comp.runPosted());
    CHECK(ran == "abcd");
    CHECK(!comp.runPosted());
}

// One wake-up for any number of functions, until the queue was found empty.
static void test_wake() {
    Composer comp(elementRoot([]() -> Element { return Text("x"); }));
    int wakes = 0;
    comp.post([] {});   // before there is a host
    comp.setPostWake([&] { ++wakes; });
    CHECK(wakes == 1);
    comp.post([] {});
    CHECK(wakes == 1);
    CHECK(comp.runPosted());
    comp.post([] {});
    CHECK(wakes == 1);   // the host is still looking
    CHECK(comp.runPosted());
    CHECK(!comp.runPosted());
    comp.post([] {});
    CHECK(wakes == 2);
    comp.setPostWake(nullptr);
    comp.post([] {});
    CHECK(wakes == 2);
}

static void test_write_recomposes_readers() {
    CrossThreadState<int> value(1);
    int seen = 0, runs = 0, otherRuns = 0;
    Composer comp(elementRoot([&]() -> Element {
        return Column(Section([&] {
                          ++runs;
                          seen = value.copy();
                          return Text(std::to_string(seen));
                      }),
                      Section([&] {
                          ++otherRuns;
                          return Text("other");
                      }));
    }));
    comp.update();
    CHECK(seen == 1 && runs == 1);

    std::thread([value] {
        for (int i = 0; i < 1000; ++i) value = i;
        value.update([](int& v) { v += 1; });
    }).join();
    CHECK(value.copy() == 1000);      // the newest, at once
    CHECK(!comp.needsRepaint());     // but nothing happens between frames
    CHECK(comp.runPosted());
    CHECK(comp.needsRepaint());
    CHECK(comp.update());
    CHECK(seen == 1000 && runs == 2 && otherRuns == 1);
    CHECK(!comp.runPosted());
    CHECK(!comp.update());
}

// A section and the onDraw that follows see the same value, even when a
// write comes in between. Handlers and coroutines see the newest.
static void test_one_value_per_frame() {
    const auto data = sharedStateOf(std::vector<int>{1, 2, 3});
    std::size_t composed = 0, drawn = 0;
    Composer comp(elementRoot([&]() -> Element {
        composed = data.copy().size();
        return DrawArea(Modifier{}.size(50, 50).clickable([&] {
            data.update([](std::vector<int>& v) { v.push_back(0); });
            data = std::vector<int>(data.copy().size() + 1);   // reads its own write
        }), [&](DrawScope&) { drawn = data.copy().size(); });
    }));
    struct NoCanvas : Canvas {
        bool init(void*) override { return true; }
        void resize(void*) override {}
        void beginFrame() override {}
        void endFrame() override {}
        bool ok() const override { return true; }
        Size measureText(std::string_view, const Font&) override { return {10, 10}; }
        void pushClip(const Rect&) override {}
        void popClip() override {}
        void fillRect(const Rect&, Color) override {}
        void fillRoundedRect(const Rect&, float, Color) override {}
        void strokeRoundedRect(const Rect&, float, float, Color) override {}
        void drawText(std::string_view, const Font&, Color, int, int) override {}
    } canvas;
    comp.update();
    std::thread([&] { data = std::vector<int>(); }).join();
    comp.draw(canvas);
    CHECK(composed == 3 && drawn == 3);
    comp.runPosted();
    comp.update();
    comp.draw(canvas);
    CHECK(composed == 0 && drawn == 0);

    comp.handleMouseDown(10, 10);
    comp.handleMouseUp(10, 10);
    CHECK(data.copy().size() == 2);
    comp.runPosted();
    comp.update();
    comp.draw(canvas);
    CHECK(composed == 2 && drawn == 2);
}

// What is not on the screen does not wake the window.
static void test_hidden_reader_sleeps() {
    CrossThreadState<int> value(0);
    auto visible = State(true);
    int seen = -1;
    Composer comp(elementRoot([&]() -> Element {
        return Column(If(visible, [&]() -> Element {
            seen = value.copy();
            return Text("x");
        }));
    }));
    comp.update();
    visible = false;
    comp.update();
    value = 1;
    while (comp.runPosted()) {}   // finds out that nobody reads it
    CHECK(!comp.needsRepaint());
    int wakes = 0;
    comp.setPostWake([&] { ++wakes; });
    value = 2;
    CHECK(wakes == 0);
    visible = true;
    comp.update();
    CHECK(seen == 2);   // awake again, with the newest value
    value = 3;
    CHECK(wakes == 1);
    comp.runPosted();
    comp.update();
    CHECK(seen == 3);
}

static void test_outlives_composer() {
    CrossThreadState<int> value(5);
    int seen = 0;
    for (int round = 0; round < 3; ++round) {
        Composer comp(elementRoot([&]() -> Element {
            seen = value.copy();
            return Text("x");
        }));
        comp.update();
        CHECK(seen == 5 + round);
        value = 6 + round;   // still waiting when the Composer goes
    }
    value = 100;
    CHECK(value.copy() == 100);
}

// The value of a CrossThreadState as an argument starts the coroutine again when it changes.
static void test_coroutine_argument() {
    CrossThreadState<int> job(1);
    std::vector<int> started;
    Composer comp(elementRoot([&]() -> Element {
        startSectionCoroutine([&started](int number) -> SectionCoroutine {
            started.push_back(number);
            co_await delay(1000);
        }, job.copy());
        return Text("x");
    }));
    comp.update();
    std::thread([job] { job = 2; }).join();
    comp.runPosted();
    comp.update();
    CHECK((started == std::vector<int>{1, 2}));
}

// ++ and += read and write in one step, so no step of another thread is lost.
static void test_no_step_is_lost() {
    const CrossThreadState<int> total(0);
    {
        const auto count = [total] {
            for (int i = 0; i < 20000; ++i) {
                ++total;
                total += 3;
                total -= 1;
                --total;
            }
        };
        const std::jthread first(count);
        const std::jthread second(count);
    }
    CHECK(total.copy() == 80000);

    // Every thread gets a number of its own.
    const CrossThreadState<int> next(0);
    std::atomic<long long> sum{0};
    {
        const auto take = [next, &sum] {
            for (int i = 0; i < 1000; ++i) {
                sum += ++next;
            }
        };
        const std::jthread first(take);
        const std::jthread second(take);
    }
    CHECK(sum == 2000LL * 2001 / 2);

    CHECK(next++ == 2000 && next.copy() == 2001);
    CHECK(next-- == 2001 && --next == 1999);
    CHECK((next -= 9) == 1990 && (next += 10) == 2000);

    const CrossThreadState<std::string> text("a");
    text += "b";
    static_assert(std::is_void_v<decltype(text += "b")>);   // no hidden copy
    CHECK(text.copy() == "ab");
}

// Two windows on two threads show the same value, while two others write it
// and drop the last handles at some point. Run with a thread or address
// sanitizer, this finds most mistakes in the locking.
static void test_threads() {
    std::atomic<int> finished{0};
    std::atomic<bool> bad{false};
    for (int round = 0; round < 40; ++round) {
        CrossThreadState<int> total(0);
        CrossThreadState<std::string> text(std::string(40, 'a'));
        std::vector<std::thread> threads;
        for (int w = 0; w < 2; ++w)
            threads.emplace_back([total, text, w] {
                for (int i = 0; i < 1000; ++i) {
                    ++total;
                    text = std::string(40, static_cast<char>('a' + (i + w) % 26));
                }
            });
        for (int u = 0; u < 2; ++u)
            threads.emplace_back([total, text, round, u, &finished, &bad] {
                std::atomic<bool> awake{false};
                int seen = 0;
                Composer comp(elementRoot([&]() -> Element {
                    const int n = total.copy();
                    if (n < seen) bad = true;   // never goes back
                    seen = n;
                    const std::string s = text.copy();
                    if (s != std::string(40, s[0])) bad = true;   // never half written
                    return Text(s);
                }));
                comp.setPostWake([&] { awake = true; });
                comp.update();
                // Some rounds leave while the others are still writing.
                const int until = round % 2 ? 2000 : 500;
                while (seen < until) {
                    if (!awake.exchange(false)) {
                        std::this_thread::yield();
                        continue;
                    }
                    while (comp.runPosted()) comp.update();
                }
                comp.setPostWake(nullptr);
                (void)u;
                ++finished;
            });
        total = CrossThreadState<int>(0);   // the threads hold the last copies
        text = CrossThreadState<std::string>();
        for (auto& t : threads) t.join();
    }
    CHECK(finished == 80);   // no wake-up was lost, or a loop would still run
    CHECK(!bad);
}

// A section reads a CrossThreadState that it keeps no copy of, and another thread
// drops the last one while the window is busy with the readers.
static void test_last_copy_dropped_elsewhere() {
    std::mutex mutex;
    CrossThreadState<int> current(0);   // guarded by mutex
    std::atomic<bool> stop{false};
    std::atomic<int> dropped{0};
    std::thread worker([&] {
        for (int i = 1; !stop; ++i) {
            CrossThreadState<int> old(i);
            {
                const std::lock_guard lock(mutex);
                std::swap(old, current);
            }
            ++dropped;
            std::this_thread::yield();
        }
    });
    {
        auto again = State(0);
        int seen = 0;
        Composer comp(elementRoot([&]() -> Element {
            CrossThreadState<int> mine;
            {
                const std::lock_guard lock(mutex);
                mine = current;
            }
            seen = mine.copy() + 0 * again;
            return Text("x");
        }));
        for (int i = 0; i < 2000 || dropped < 1000; ++i) {
            again = i;
            comp.update();
            comp.runPosted();
        }
        CHECK(seen > 0);
    }
    stop = true;
    worker.join();
}

int main() {
    test_post_order_and_errors();
    test_wake();
    test_write_recomposes_readers();
    test_one_value_per_frame();
    test_hidden_reader_sleeps();
    test_outlives_composer();
    test_coroutine_argument();
    test_no_step_is_lost();
    test_threads();
    test_last_copy_dropped_elsewhere();
    std::printf("Shared state tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
