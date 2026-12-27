// Miune - tests for what a part keeps: watch, watchAcrossThreads, store, storeResultOf.

#include <cstddef>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/shared_state.hpp"
#include "miune/core/store.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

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

// Neither copied nor moved, as an object with a thread or a mutex is.
struct Engine {
    explicit Engine(int start) : speed(start) { ++made; }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    ~Engine() { ++destroyed; }

    std::mutex mutex;
    int speed;
    static inline int made = 0;
    static inline int destroyed = 0;
};

// Writes down when it is destroyed.
struct Witness {
    Witness(std::string& destroyedNames, char ownName) : log(destroyedNames), name(ownName) {}
    Witness(const Witness&) = delete;
    Witness& operator=(const Witness&) = delete;
    ~Witness() { log += name; }

    std::string& log;
    char name;
};

static_assert(std::is_same_v<decltype(watch(1)), State<int>>);
static_assert(std::is_same_v<decltype(watchAcrossThreads(1)), SharedState<int>>);
static_assert(std::is_same_v<decltype(store<Engine>(1)), Engine&>);
static_assert(std::is_same_v<decltype(storeResultOf([] { return 1; })), StoredResult<int>>);
static_assert(std::is_same_v<decltype(storeResultOf([] { return 1; }).value()), const int&>);

void test_watch_redraws() {
    int runs = 0;
    test::Scene scene(elementRoot([&] {
        ++runs;
        const auto count = watch(0);
        return Button("+1 to " + std::to_string(count),
                      Modifier{}.clickable([count] { count = count + 1; }));
    }));
    scene.clickText("+1 to 0");
    scene.frame();
    CHECK(scene.canvas.findText("+1 to 1") != nullptr);
    CHECK(runs == 2);
}

void test_store_keeps_one_object() {
    Engine::made = 0;
    Engine::destroyed = 0;
    int runs = 0;
    const Engine* first = nullptr;
    const auto redraw = mutableStateOf(0);
    const auto shown = mutableStateOf(true);
    test::Scene scene(elementRoot([&] {
        return If(shown, [&] {
            ++runs;
            auto& engine = store<Engine>(5);
            if (first == nullptr) {
                first = &engine;
            }
            CHECK(first == &engine);
            ++engine.speed;   // redraws nothing
            return Text(std::to_string(engine.speed) + "/" + std::to_string(redraw));
        });
    }));
    scene.frame();
    scene.frame();
    CHECK(runs == 1);
    redraw = 1;
    scene.frame();
    CHECK(runs == 2);
    CHECK(scene.canvas.findText("7/1") != nullptr);
    CHECK(Engine::made == 1 && Engine::destroyed == 0);

    shown = false;
    scene.frame();
    CHECK(Engine::destroyed == 1);
}

// A type that can be copied may be stored too.
void test_store_a_vector() {
    const auto redraw = mutableStateOf(0);
    std::size_t size = 0;
    test::Scene scene(elementRoot([&] {
        auto& seen = store<std::vector<int>>();
        seen.push_back(redraw);
        size = seen.size();
        return Text("seen");
    }));
    scene.frame();
    redraw = 1;
    scene.frame();
    CHECK(size == 2);
}

void test_result_is_made_once() {
    int calls = 0;
    const int* first = nullptr;
    const auto redraw = mutableStateOf(0);
    test::Scene scene(elementRoot([&] {
        const auto items = storeResultOf([&] {
            ++calls;
            return std::vector<int>{1, 2, 3};
        });
        if (first == nullptr) {
            first = items.value().data();
        }
        CHECK(first == items.value().data());
        return Text(std::to_string(items.value().size()) + "/" + std::to_string(redraw));
    }));
    scene.frame();
    redraw = 1;
    scene.frame();
    CHECK(calls == 1);
    CHECK(scene.canvas.findText("3/1") != nullptr);
}

// The last one made goes first, so a thread may use an object stored above it.
void test_destroyed_in_reverse_order() {
    std::string log;
    const auto shown = mutableStateOf(true);
    {
        test::Scene scene(elementRoot([&] {
            return If(shown, [&] {
                store<Witness>(log, 'a');
                store<Witness>(log, 'b');
                store<Witness>(log, 'c');
                return Text("kept");
            });
        }));
        scene.frame();
        CHECK(log.empty());
        shown = false;
        scene.frame();
        CHECK(log == "cba");

        log.clear();
        shown = true;
        scene.frame();
    }
    CHECK(log == "cba");   // the window closed
}

// An inner part goes before the part around it, which may own what it uses.
void test_inner_parts_go_first() {
    std::string log;
    const auto shown = mutableStateOf(true);
    const auto Panel = [&log] {
        store<Witness>(log, 'i');
        return Text("panel");
    };
    const auto Screen = [&log, &shown, &Panel] {
        store<Witness>(log, 'o');
        return Column(If(shown, Panel), Section(Panel));
    };
    {
        test::Scene scene(elementRoot(Screen));
        shown = false;
        scene.frame();
        CHECK(log == "i");   // the hidden panel
    }
    CHECK(log == "iio");   // the window closed
}

// close() destroys everything at once, as when the window closes.
void test_close() {
    std::string log;
    int runs = 0;
    test::Scene scene(elementRoot([&] {
        ++runs;
        store<Witness>(log, 'o');
        return Text("screen");
    }));
    scene.composer.close();
    CHECK(log == "o");
    CHECK(!scene.frame());
    CHECK(runs == 1);
    scene.composer.close();
    CHECK(log == "o");
}

Element Note() {
    const auto pages = watch(100);
    return Text("note " + std::to_string(pages.value()));
}

Element Counter() {
    const auto count = watch(0);
    return Button("count " + std::to_string(count.value()),
                  Modifier{}.clickable([count] { count = count + 1; }));
}

Element Sized(int size) {
    const auto kept = watch(size);
    return Text("size " + std::to_string(kept.value()));
}

Element Named(int number) {
    const auto kept = watch(number * 10);
    return Text("name " + std::to_string(kept.value()));
}

// A part that comes and goes takes nothing from the ones after it.
void test_a_hidden_part_keeps_its_place() {
    const auto shown = mutableStateOf(true);
    test::Scene scene(
        elementRoot([shown] { return Column(If(shown.value(), Note), Counter, Element::none()); }));
    scene.clickText("count 0");
    scene.frame();
    CHECK(scene.canvas.findText("count 1") != nullptr);

    shown = false;
    scene.frame();
    CHECK(scene.canvas.findText("note 100") == nullptr);
    CHECK(scene.canvas.findText("count 1") != nullptr);

    shown = true;
    scene.frame();
    CHECK(scene.canvas.findText("note 100") != nullptr);
    CHECK(scene.canvas.findText("count 1") != nullptr);
}

// Two sections that take turns at one place do not share what they keep.
void test_sections_that_take_turns() {
    const auto first = mutableStateOf(true);
    test::Scene scene(elementRoot([first] {
        return Column(If(first.value(), Note, Counter),
                      first.value() ? Section(Sized, 1) : Section(Named, 2),
                      If(first.value(), [] { return Sized(3); }, [] { return Sized(4); }));
    }));
    CHECK(scene.canvas.findText("note 100") != nullptr);
    CHECK(scene.canvas.findText("size 1") != nullptr);
    CHECK(scene.canvas.findText("size 3") != nullptr);
    first = false;
    scene.frame();
    CHECK(scene.canvas.findText("count 0") != nullptr);
    CHECK(scene.canvas.findText("name 20") != nullptr);
    CHECK(scene.canvas.findText("size 4") != nullptr);
}

bool contains(const std::vector<std::string>& errors, std::string_view text) {
    return errors.size() == 1 && errors[0].find(text) != std::string::npos;
}

// A call in an `if` takes nothing from the calls after it, and starts again each time.
void test_watch_in_an_if() {
    const auto showDepth = mutableStateOf(false);
    std::optional<State<int>> depth;
    test::Scene scene(elementRoot([&, showDepth] {
        std::string text;
        if (showDepth.value()) {
            depth = watch(12);
            text = "depth " + std::to_string(depth->value()) + " ";
        }
        const auto speed = watch(5);
        return Text(text + "speed " + std::to_string(speed.value()));
    }));
    CHECK(scene.canvas.findText("speed 5") != nullptr);
    showDepth = true;
    scene.frame();
    CHECK(scene.canvas.findText("depth 12 speed 5") != nullptr);
    depth->set(20);
    scene.frame();
    CHECK(scene.canvas.findText("depth 20 speed 5") != nullptr);
    showDepth = false;
    scene.frame();
    showDepth = true;
    scene.frame();
    CHECK(scene.canvas.findText("depth 12 speed 5") != nullptr);
    CHECK(scene.errors.empty());
}

struct Tracked {
    Tracked(std::vector<std::string>& log, std::string name) : log(log), name(std::move(name)) {
        log.push_back("+" + this->name);
    }
    ~Tracked() { log.push_back("-" + name); }
    Tracked(const Tracked&) = delete;
    Tracked& operator=(const Tracked&) = delete;
    std::vector<std::string>& log;
    std::string name;
};

// Two calls that keep the same type are told apart, and only the one in the `if` goes.
void test_store_in_an_if() {
    const auto turbo = mutableStateOf(false);
    std::vector<std::string> log;
    test::Scene scene(elementRoot([&log, turbo] {
        std::string names;
        if (turbo.value()) {
            names += store<Tracked>(log, "boost").name + " ";
        }
        names += store<Tracked>(log, "engine").name;
        return Text(names);
    }));
    turbo = true;
    scene.frame();
    CHECK(scene.canvas.findText("boost engine") != nullptr);
    turbo = false;
    scene.frame();
    CHECK(scene.canvas.findText("engine") != nullptr);
    CHECK((log == std::vector<std::string>{"+engine", "+boost", "-boost"}));
    CHECK(scene.errors.empty());
}

// A section inside may use what the `if` around it keeps, so it goes first.
void test_section_in_an_if_goes_before_what_it_uses() {
    const auto turbo = mutableStateOf(true);
    std::vector<std::string> log;
    test::Scene scene(elementRoot([&log, turbo]() -> Element {
        if (turbo.value()) {
            store<Tracked>(log, "outer");
            return Column(Section([&log] { return Text(store<Tracked>(log, "inner").name); }));
        }
        return Text("off");
    }));
    turbo = false;
    scene.frame();
    CHECK((log == std::vector<std::string>{"+outer", "+inner", "-inner", "-outer"}));
}

// Each turn of a loop keeps its own object, and the loop may grow and shrink.
void test_watch_in_a_loop() {
    const auto count = mutableStateOf(1);
    test::Scene scene(elementRoot([count] {
        int sum = 0;
        for (int i = 0; i < count.value(); ++i) {
            sum += watch(i + 1).value();
        }
        return Text("sum " + std::to_string(sum) + " last " + std::to_string(watch(9).value()));
    }));
    count = 3;
    scene.frame();
    CHECK(scene.canvas.findText("sum 6 last 9") != nullptr);
    count = 2;
    scene.frame();
    CHECK(scene.canvas.findText("sum 3 last 9") != nullptr);
    CHECK(scene.errors.empty());
}

void test_watch_outside_a_section() {
    test::Scene scene(elementRoot(
        [] { return Button("go", Modifier{}.clickable([] { watch(0).set(1); })); }));
    scene.clickText("go");
    CHECK(contains(scene.errors, "work only while its function runs"));

    bool thrown = false;
    try {
        (void)watch(0);
    } catch (const std::logic_error&) {
        thrown = true;
    }
    CHECK(thrown);
}

// Another thread may not write what the screen shows, but may write a State that
// nothing shows.
void test_state_written_by_another_thread() {
    const auto level = mutableStateOf(0);
    const auto write = [level](int value) {
        bool thrown = false;
        std::thread([&] {
            try {
                level.set(value);
            } catch (const std::logic_error&) {
                thrown = true;
            }
        }).join();
        return !thrown;
    };
    CHECK(write(1));
    {
        test::Scene scene(
            elementRoot([level] { return Text("level " + std::to_string(level.value())); }));
        CHECK(!write(2));
        CHECK(level.value() == 1);
        level.set(3);
        scene.frame();
        CHECK(scene.canvas.findText("level 3") != nullptr);
        scene.composer.close();
    }
    CHECK(write(4));
}

void test_across_threads() {
    std::optional<SharedState<int>> shared;
    test::Scene scene(elementRoot([&shared] {
        const auto percent = watchAcrossThreads(0);
        shared = percent;
        return Text(std::to_string(percent) + "%");
    }));
    CHECK(scene.canvas.findText("0%") != nullptr);
    std::thread([percent = *shared] { percent = 100; }).join();
    scene.frame();
    CHECK(scene.canvas.findText("100%") != nullptr);
}

} // namespace

int main() {
    test_watch_redraws();
    test_store_keeps_one_object();
    test_store_a_vector();
    test_result_is_made_once();
    test_destroyed_in_reverse_order();
    test_inner_parts_go_first();
    test_close();
    test_a_hidden_part_keeps_its_place();
    test_sections_that_take_turns();
    test_watch_in_an_if();
    test_store_in_an_if();
    test_section_in_an_if_goes_before_what_it_uses();
    test_watch_in_a_loop();
    test_watch_outside_a_section();
    test_state_written_by_another_thread();
    test_across_threads();
    std::printf("Store tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
