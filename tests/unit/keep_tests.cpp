// Miune - tests for what a part keeps: watch, watchAcrossThreads, keep, keepResultOf.

#include <cstddef>
#include <cstdio>
#include <mutex>
#include <optional>
#include <source_location>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/cross_thread_state.hpp"
#include "miune/core/keep.hpp"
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

// Does the compiler's name of the function say that watch() may be called here?
#define MAY_WATCH_HERE                                                                             \
    detail::mayReturnElement(std::source_location::current().function_name())

static_assert(!MAY_WATCH_HERE);   // a global

[[maybe_unused]] int Helper(Element) {
    static_assert(!MAY_WATCH_HERE);
    return 0;
}
[[maybe_unused]] void Nothing() { static_assert(!MAY_WATCH_HERE); }
template <typename T>
State<T> SharedHelper(T value) {
    static_assert(!MAY_WATCH_HERE);
    return State<T>(value);
}
template State<int> SharedHelper(int);

struct Page {
    [[maybe_unused]] static Element Title() {
        static_assert(MAY_WATCH_HERE);
        return Text("title");
    }
};
template <typename T>
Element Gauge(T) {
    static_assert(MAY_WATCH_HERE);
    return Text("gauge");
}
template Element Gauge(int);

[[maybe_unused]] Element Types() {
    static_assert(MAY_WATCH_HERE);
    [[maybe_unused]] const auto lambda = [] { static_assert(MAY_WATCH_HERE); };
    static_assert(std::is_same_v<decltype(watch(1)), State<int>>);
    static_assert(std::is_same_v<decltype(watchAcrossThreads(1)), CrossThreadState<int>>);
    static_assert(std::is_same_v<decltype(keep<Engine>(1)), Engine&>);
    static_assert(std::is_same_v<decltype(keepResultOf([] { return 1; })), KeptResult<int>>);
    static_assert(
        std::is_same_v<decltype(keepResultOf([] { return 1; }).value()), const int&>);
    return Text("types");
}

// The names that the compilers give.
static_assert(detail::mayReturnElement("miune::v1::Element Ship(int)"));
static_assert(detail::mayReturnElement("class miune::v1::Element __cdecl Ship(int)"));
static_assert(detail::mayReturnElement("static miune::v1::Element Page::Title()"));
static_assert(detail::mayReturnElement("auto Ship(int)"));
static_assert(!detail::mayReturnElement("int Boost()"));
static_assert(!detail::mayReturnElement("int __cdecl Boost(class miune::v1::Element)"));
static_assert(!detail::mayReturnElement("int MakeElement()"));
static_assert(!detail::mayReturnElement("std::vector<miune::v1::Element> Rows()"));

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
    const auto redraw = State(0);
    const auto shown = State(true);
    test::Scene scene(elementRoot([&] {
        return If(shown, [&] {
            ++runs;
            auto& engine = keep<Engine>(5);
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

// A type that can be copied may be kept too.
void test_store_a_vector() {
    const auto redraw = State(0);
    std::size_t size = 0;
    test::Scene scene(elementRoot([&] {
        auto& seen = keep<std::vector<int>>();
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
    const auto redraw = State(0);
    test::Scene scene(elementRoot([&] {
        const auto items = keepResultOf([&] {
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

// The last one made goes first, so a thread may use an object kept above it.
void test_destroyed_in_reverse_order() {
    std::string log;
    const auto shown = State(true);
    {
        test::Scene scene(elementRoot([&] {
            return If(shown, [&] {
                keep<Witness>(log, 'a');
                keep<Witness>(log, 'b');
                keep<Witness>(log, 'c');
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
    const auto shown = State(true);
    const auto Panel = [&log] {
        keep<Witness>(log, 'i');
        return Text("panel");
    };
    const auto Screen = [&log, &shown, &Panel] {
        keep<Witness>(log, 'o');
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
        keep<Witness>(log, 'o');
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
    const auto shown = State(true);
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
    const auto first = State(true);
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
    const auto showDepth = State(false);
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
    const auto turbo = State(false);
    std::vector<std::string> log;
    test::Scene scene(elementRoot([&log, turbo] {
        std::string names;
        if (turbo.value()) {
            names += keep<Tracked>(log, "boost").name + " ";
        }
        names += keep<Tracked>(log, "engine").name;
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
    const auto turbo = State(true);
    std::vector<std::string> log;
    test::Scene scene(elementRoot([&log, turbo]() -> Element {
        if (turbo.value()) {
            keep<Tracked>(log, "outer");
            return Column(Section([&log] { return Text(keep<Tracked>(log, "inner").name); }));
        }
        return Text("off");
    }));
    turbo = false;
    scene.frame();
    CHECK((log == std::vector<std::string>{"+outer", "+inner", "-inner", "-outer"}));
}

Element Clicks(std::string name) {
    const auto clicks = watch(0);
    return Button(name + " " + std::to_string(clicks.value()),
                  Modifier{}.clickable([clicks] { clicks = clicks + 1; }));
}

// Two calls of a function are the same watch, so the second one is an error, and neither
// takes the value of the other.
void test_function_called_twice() {
    const auto both = State(false);
    test::Scene scene(elementRoot([both] {
        return both.value() ? Column(Clicks("front"), Clicks("rear")) : Column(Clicks("rear"));
    }));
    scene.clickText("rear 0");
    scene.frame();
    both = true;
    scene.frame();
    CHECK(contains(scene.errors, "ran twice in one run of a section"));
    CHECK(contains(scene.errors, "keep_tests.cpp:"));
    CHECK(scene.canvas.findText("rear 1") != nullptr);   // the last good screen stays

    scene.errors.clear();
    both = false;
    scene.frame();
    CHECK(scene.errors.empty());
    CHECK(scene.canvas.findText("rear 1") != nullptr);
}

void test_section_for_each_call() {
    test::Scene scene(elementRoot([] {
        return Column(Section(Clicks, std::string("front")), Section(Clicks, std::string("rear")));
    }));
    scene.clickText("rear 0");
    scene.frame();
    CHECK(scene.canvas.findText("front 0") != nullptr);
    CHECK(scene.canvas.findText("rear 1") != nullptr);
    CHECK(scene.errors.empty());
}

void test_loop_is_an_error() {
    const auto count = State(1);
    test::Scene scene(elementRoot([count] {
        int sum = 0;
        for (int i = 0; i < count.value(); ++i) {
            sum += watch(i + 1).value();
            keep<Engine>(i);
        }
        return Text("sum " + std::to_string(sum));
    }));
    CHECK(scene.errors.empty());
    count = 3;
    scene.frame();
    CHECK(contains(scene.errors, "ran twice in one run of a section"));
}

// Two lists in one section are two calls: each keeps its own place.
void test_lists_keep_their_own_place() {
    const auto both = State(false);
    const auto row = [](int i) { return Text("row " + std::to_string(i)); };
    test::Scene scene(elementRoot([both, row] {
        const auto size = Modifier{}.height(40);
        return Column(both.value() ? LazyColumn(100, 20, size, row) : Element::none(),
                      LazyColumn(100, 20, size, row));
    }));
    scene.composer.handleMouseWheel(5, 5, -5);
    scene.frame();
    CHECK(scene.canvas.findText("row 0") == nullptr);
    both = true;
    scene.frame();
    CHECK(scene.canvas.findText("row 0") != nullptr);   // the new list starts at its top
    CHECK(scene.errors.empty());
}

void test_watch_outside_a_section() {
    test::Scene scene(elementRoot(
        [] { return Button("go", Modifier{}.clickable([] { watch(0).set(1); })); }));
    scene.clickText("go");
    CHECK(contains(scene.errors, "work only while its function runs"));

    bool thrown = false;
    try {
        [] { (void)watch(0); }();
    } catch (const std::logic_error&) {
        thrown = true;
    }
    CHECK(thrown);
}

// Another thread may not write what the screen shows, but may write a State that
// nothing shows.
void test_state_written_by_another_thread() {
    const auto level = State(0);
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
    std::optional<CrossThreadState<int>> shared;
    test::Scene scene(elementRoot([&shared] {
        const auto percent = watchAcrossThreads(0);
        shared = percent;
        return Text(std::to_string(percent.copy()) + "%");
    }));
    CHECK(scene.canvas.findText("0%") != nullptr);
    std::thread([percent = *shared] { percent = 100; }).join();
    scene.frame();
    CHECK(scene.canvas.findText("100%") != nullptr);
}

} // namespace

// The arguments go to the constructor as they are: moved, by reference, and into an object
// that cannot move itself.
static void test_keep_forwards_arguments() {
    struct Part {
        Part(std::unique_ptr<int> size_, int& made, const std::string& name_)
            : size(std::move(size_)), name(name_) {
            ++made;
        }
        Part(const Part&) = delete;
        std::unique_ptr<int> size;
        std::string name;
    };
    int made = 0;
    const State<int> redraws(0);
    test::Scene s(elementRoot([&made, redraws]() -> Element {
        const auto& part = keep<Part>(std::make_unique<int>(7), made, "mast");
        return Text("{} {} {}", part.name, *part.size, redraws);
    }));
    CHECK(s.canvas.findText("mast 7 0") != nullptr);
    redraws = 1;
    s.frame();
    CHECK(s.canvas.findText("mast 7 1") != nullptr);
    CHECK(made == 1);
}

struct Chart {
    std::string file;
    int zoom = 0;
};
int g_chartsLoaded = 0;
Chart LoadChart(const std::string& file, int zoom) {
    ++g_chartsLoaded;
    return {file, zoom};
}

// Made again for another argument, and only then. A State counts by its value.
void test_result_for_arguments() {
    g_chartsLoaded = 0;
    const State<std::string> file(std::string("hel.png"));
    const State<int> other(0);
    test::Scene s(elementRoot([&]() -> Element {
        const auto chart = keepResultOf(LoadChart, file, 2);
        static_assert(std::is_same_v<decltype(chart), const KeptResult<Chart>>);
        return Text("{} {} {}", chart.value().file, chart.value().zoom, other);
    }));
    CHECK(s.canvas.findText("hel.png 2 0") != nullptr);
    other = 1;
    s.frame();
    CHECK(s.canvas.findText("hel.png 2 1") != nullptr);
    CHECK(g_chartsLoaded == 1);
    file = "sopot.png";
    s.frame();
    CHECK(s.canvas.findText("sopot.png 2 1") != nullptr);
    CHECK(g_chartsLoaded == 2);
}

// An argument that did not change is compared where it is, without a copy.
struct Ships {
    std::vector<int> ids;
    static inline int copies = 0;
    explicit Ships(std::vector<int> all) : ids(std::move(all)) {}
    Ships(const Ships& other) : ids(other.ids) { ++copies; }
    Ships(Ships&&) = default;
    Ships& operator=(const Ships&) = default;
    bool operator==(const Ships& other) const { return ids == other.ids; }
};
void test_arguments_are_copied_only_on_a_change() {
    const State<Ships> ships(Ships({1, 2, 3}));
    const State<int> other(0);
    test::Scene s(elementRoot([&]() -> Element {
        const auto count = keepResultOf([](const Ships& all) { return all.ids.size(); }, ships);
        return Text("{} {}", count.value(), other);
    }));
    CHECK(s.canvas.findText("3 0") != nullptr);
    const int before = Ships::copies;
    other = 1;
    s.frame();
    CHECK(s.canvas.findText("3 1") != nullptr);
    CHECK(Ships::copies == before);
}

// A result made from another one follows it. The handle is compared, so Chart needs no ==.
void test_result_of_a_result() {
    int titles = 0;
    const State<int> zoom(1);
    const State<int> other(0);
    test::Scene s(elementRoot([&]() -> Element {
        const auto chart = keepResultOf(LoadChart, "hel.png", zoom);
        const auto title = keepResultOf(
            [&titles](const KeptResult<Chart>& from) {
                ++titles;
                return from.value().file + " x" + std::to_string(from.value().zoom);
            },
            chart);
        return Text("{} {}", title.value(), other);
    }));
    CHECK(s.canvas.findText("hel.png x1 0") != nullptr);
    other = 1;
    s.frame();
    CHECK(titles == 1);
    zoom = 2;
    s.frame();
    CHECK(s.canvas.findText("hel.png x2 1") != nullptr);
    CHECK(titles == 2);
}

// A function that throws is asked again at the next run.
void test_result_after_an_error() {
    int calls = 0;
    std::string failure;
    const State<int> redraw(0);
    test::Scene s(elementRoot([&]() -> Element {
        (void)redraw.value();
        try {
            const auto half = keepResultOf(
                [&calls](int number) {
                    if (++calls == 1) {
                        throw std::runtime_error("busy");
                    }
                    return number / 2;
                },
                8);
            return Text("{}", half.value());
        } catch (const std::runtime_error& error) {
            failure = error.what();
            return Text("failed");
        }
    }));
    CHECK(failure == "busy");
    redraw = 1;
    s.frame();
    CHECK(s.canvas.findText("4") != nullptr);
    CHECK(calls == 2);
}

int main() {
    test_result_for_arguments();
    test_arguments_are_copied_only_on_a_change();
    test_result_of_a_result();
    test_result_after_an_error();
    test_keep_forwards_arguments();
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
    test_function_called_twice();
    test_section_for_each_call();
    test_loop_is_an_error();
    test_lists_keep_their_own_place();
    test_watch_outside_a_section();
    test_state_written_by_another_thread();
    test_across_threads();
    std::printf("Store tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
