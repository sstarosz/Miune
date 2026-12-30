// Miune — how long realistic screens take, and that a screen at rest does no work.
//
//   miune_benchmark                    every screen
//   miune_benchmark --only plot        one of them
//   miune_benchmark --quick            a few rounds: the check that runs with the tests
//
// Milliseconds, the median of many rounds, drawn into a picture with no window:
//
//   rebuild   every section runs again, and the layout
//   layout    the layout alone, as after a new window size
//   paint     drawing the whole window
//   change    the frame after one ordinary change, such as a scroll or a typed letter
//
// On Linux it is the time the UI thread is busy, without the time it waits for
// the GPU. Elsewhere that wait is included. On Windows Direct2D draws, as for every
// OffscreenView, not the Vulkan canvas of a window. Compare runs of one machine only.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __linux__
#include <ctime>
#endif

#include "demo_ui.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 900;

double nowMs() {
#ifdef __linux__
    timespec busy{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &busy);
    return static_cast<double>(busy.tv_sec) * 1e3 + static_cast<double>(busy.tv_nsec) / 1e6;
#else
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<double, std::milli>(now).count();
#endif
}

struct Screen {
    std::string name;
    Composer::RootFn root;
    std::function<void(OffscreenView &, int)> change; // the round, from 0
    bool animated = false;                            // never at rest
};

const std::string kSentence =
    "The quick brown fox jumps over the lazy dog, then sleeps in the sun. ";

// ---- the screens --------------------------------------------------------------

Screen demo() {
    // The change is a step of its progress bar.
    return {.name = "demo",
            .root = elementRoot(MiuneApp),
            .change = [](OffscreenView &view, int) { view.advance(50); },
            .animated = true};
}

Element listRow(int index) {
    return Row(Modifier{}.fillMaxWidth().padding(8, 4).hoverBackground(currentTheme().trackOff),
               Text("Item " + std::to_string(index + 1)), Spacer(Modifier{}.weight(1)),
               Text("updated " + std::to_string(index % 60) + " min ago",
                    {.font = currentTheme().captionFont, .color = currentTheme().textSecondary}),
               Button("Open", Modifier{}.clickable([] {})));
}

void scroll(OffscreenView &view, int round) {
    // Down for a while, then back up.
    view.composer().handleMouseWheel(kWidth / 2, kHeight / 2, round / 20 % 2 == 0 ? -1.f : 1.f);
    view.frame();
}

Screen longList() {
    return {.name = "list",
            .root = elementRoot([] {
                return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight(), For(1000, listRow));
            }),
            .change = scroll};
}

Screen lazyList() {
    return {.name = "lazy-list",
            .root = elementRoot([] {
                return LazyColumn(Modifier{}.fillMaxWidth().height(kHeight), 100'000, 36, listRow);
            }),
            .change = scroll};
}

Screen plot() {
    constexpr int kPoints = 50'000;
    std::vector<PlotSeries> start(3);
    for (std::size_t line = 0; line < start.size(); ++line) {
        start[line].label = "Series " + std::to_string(line + 1);
        for (int i = 0; i < kPoints; ++i) {
            start[line].points.push_back(
                {i * 0.01, std::sin(i * 0.001 * static_cast<double>(line + 1)) * 40.0});
        }
    }
    const State<std::vector<PlotSeries>> series(std::move(start));
    return {.name = "plot",
            .root = elementRoot([series] {
                return LinePlot(series.value(), Modifier{}.fillMaxWidth().height(kHeight),
                                {.xTitle = "Time (s)", .yTitle = "Speed (kn)"});
            }),
            .change = [series](OffscreenView &view, int round) {
                std::vector<PlotSeries> next = series.value();
                for (PlotSeries &line : next) {
                    line.points.push_back({(kPoints + round) * 0.01, 10.0});
                }
                series.set(std::move(next));
                view.frame();
            }};
}

// 150 lines of text in three columns, and one value that changes.
Screen muchText() {
    const State<int> value(0);
    return {.name = "text",
            .root = elementRoot([value] {
                return Column(
                    Modifier{}.fillMaxWidth().fillMaxHeight().padding(12),
                    Section([value]() -> Element {
                        return Text("Value: " + std::to_string(value.value()),
                                    {.font = currentTheme().titleFont});
                    }),
                    Row(Modifier{}.fillMaxWidth(), For(3, [](int column) -> Element {
                            return Column(Modifier{}.weight(1), For(50, [column](int line) {
                                              return Text(std::to_string(column * 50 + line) +
                                                              ". " + kSentence.substr(0, 50),
                                                          {.font = currentTheme().captionFont});
                                          }));
                        })));
            }),
            .change = [value](OffscreenView &view, int round) {
                value.set(round + 1);
                view.frame();
            }};
}

// A text of about 11 kB with no two lines alike, being typed in.
Screen editor() {
    std::string text;
    for (int paragraph = 0; paragraph < 15; ++paragraph) {
        for (int sentence = 0; sentence < 10; ++sentence) {
            text += std::to_string(paragraph * 10 + sentence) + ": " + kSentence;
        }
        text += '\n';
    }
    const State<std::string> notes(std::move(text));
    return {.name = "editor",
            .root = elementRoot(
                [notes] { return TextArea(notes, Modifier{}.fillMaxWidth().height(kHeight)); }),
            .change = [](OffscreenView &view, int) {
                if (view.composer().focusedNode() == nullptr) {
                    view.composer().focusNext();
                }
                view.composer().handleText("a");
                view.frame();
            }};
}

// ---- measuring ------------------------------------------------------------------

// Slow work gets fewer rounds, so that a run stays short.
template <typename Work> double medianMs(int rounds, Work &&work) {
    constexpr double kEnoughMs = 1000.0;
    constexpr int kFewest = 3;
    std::vector<double> times;
    double total = 0.0;
    for (int round = 0; round < rounds && (round < kFewest || total < kEnoughMs); ++round) {
        const double start = nowMs();
        work(round);
        times.push_back(nowMs() - start);
        total += times.back();
    }
    const auto middle = times.begin() + static_cast<std::ptrdiff_t>(times.size() / 2);
    std::ranges::nth_element(times, middle);
    return *middle;
}

// Whether nothing runs, is laid out or is drawn while nothing happens, and
// while the pointer moves over an element that does not react to it.
bool restsWhenIdle(OffscreenView &view, const Screen &screen) {
    for (int round = 0; round < 5; ++round) {
        view.frame(); // what the screen still had to do
    }
    bool rests = true;
    const auto check = [&](bool ok, std::string_view what) {
        if (!ok) {
            std::println("FAIL {}: {}", screen.name, what);
            rests = false;
        }
    };
    check(!view.frame() && !view.advance(1000), "a screen at rest is drawn again");
    check(view.composer().nextCoroutineDeadlineMs() < 0, "a screen at rest wakes the window");
    view.composer().handleMouseMove(kWidth / 2, kHeight / 2);
    view.frame();
    view.composer().handleMouseMove(kWidth / 2 + 1, kHeight / 2);
    check(!view.frame(), "moving the pointer within an element draws the screen again");
    view.composer().handleMouseLeave();
    view.frame();
    return rests;
}

bool run(const Screen &screen, int rounds) {
    OffscreenView view(screen.root, kWidth, kHeight);
    if (!view.ok()) {
        std::println("{}: SKIPPED (nothing to draw with)", screen.name);
        return true;
    }
    Composer &composer = view.composer();
    const bool rests = screen.animated || restsWhenIdle(view, screen);

    const double rebuild = medianMs(rounds, [&](int) {
        composer.setRoot(screen.root);
        composer.update();
    });
    const double layout = medianMs(rounds, [&](int) {
        composer.setViewport(kWidth, kHeight);
        composer.update();
    });
    const double layoutAndPaint = medianMs(rounds, [&](int) {
        composer.setViewport(kWidth, kHeight);
        view.frame();
    });
    const double change = medianMs(rounds, [&](int round) { screen.change(view, round); });
    std::println("{:<10} {:>7} {:>9.3f} {:>9.3f} {:>9.3f} {:>9.3f}", screen.name,
                 composer.stats().nodeCount, rebuild, layout,
                 std::max(0.0, layoutAndPaint - layout), change);
    for (const std::string &error : view.errors()) {
        std::println("FAIL {}: {}", screen.name, error);
    }
    return rests && view.errors().empty();
}

} // namespace

int main(int argc, char **argv) {
    struct Options {
        std::string only;
        int rounds = 200;
        bool quick = false;
    } options;
    Arguments arguments(options, "miune_benchmark", "Measures how long realistic screens take.");
    arguments.describe(options.only, "SCREEN", "measure this screen alone")
        .describe(options.rounds, "times each step is measured, at most")
        .describe(options.quick, "3 rounds, to check that it works");
    const auto parsed = arguments.parse(argc, argv);
    if (!parsed) {
        std::println(stderr, "{}", parsed.error());
        return 2;
    }
    if (*parsed == Parsed::Help) {
        std::print("{}", arguments.help());
        return 0;
    }
    const int rounds = options.quick ? 3 : std::max(1, options.rounds);

    bool ok = true;
    bool found = false;
    std::println("{:<10} {:>7} {:>9} {:>9} {:>9} {:>9}   (ms)", "screen", "nodes", "rebuild",
                 "layout", "paint", "change");
    for (const Screen &screen : {demo(), longList(), lazyList(), plot(), muchText(), editor()}) {
        if (options.only.empty() || options.only == screen.name) {
            found = true;
            ok = run(screen, rounds) && ok;
        }
    }
    if (!found) {
        std::println(stderr, "no screen is called {}", options.only);
        return 2;
    }
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
