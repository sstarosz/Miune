// Miune — live data from another thread.
//
// A worker thread measures a made-up signal a thousand times a second and
// publishes it through a SharedState. Writing it is all that the worker does
// about the UI: the window wakes up, and a LinePlot shows the newest seconds
// once per frame. The button starts a slow job on a thread of its own, which reports
// back the same way.

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "miune/backend/win32/app.hpp"
#include "miune/backend/win32/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

struct Signal {
    static constexpr double kShown = 5.0;   // seconds
    PlotSeries samples{.label = "Signal", .width = 1.f};
    PlotSeries average{.label = "Average"};
    long long taken = 0;
};

static void Measure(const SharedState<Signal>& signal, const SharedState<bool>& paused,
                    const std::atomic<bool>& stop) {
    std::mt19937 random{1};
    std::normal_distribution<float> noise(0.f, 0.03f);
    double t = 0.0, average = 0.0;
    for (auto next = std::chrono::steady_clock::now(); !stop;) {
        // Sleeping takes longer than a millisecond: catch up with the clock.
        std::vector<PlotPoint> fresh, smooth;
        for (const auto now = std::chrono::steady_clock::now(); next <= now;
             next += std::chrono::milliseconds(1)) {
            if (paused) continue;
            t += 0.001;
            const double v = 0.6 * std::sin(t * 5.0) * std::cos(t * 0.7) +
                             0.2 * std::sin(t * 23.0) + noise(random);
            average += (v - average) * 0.01;
            fresh.push_back({t, v});
            smooth.push_back({t, average});
        }
        if (!fresh.empty())
            signal.update([&](Signal& s) {
                for (auto [series, points] : {std::pair{&s.samples, &fresh},
                                              std::pair{&s.average, &smooth}}) {
                    series->points.insert(series->points.end(), points->begin(), points->end());
                    series->keepLast(Signal::kShown);
                }
                s.taken += static_cast<long long>(fresh.size());
            });
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static const double kWindows[] = {1.0, 2.0, Signal::kShown};   // seconds

static Element Plot(SharedState<Signal> signal, State<int> lines, State<int> window) {
    Signal s = signal;
    if (lines == 1) s.average = {};
    if (lines == 2) s.samples = {};
    return LinePlot({s.samples, s.average},
                    Modifier{}.fillMaxWidth().weight(1.f).background(currentTheme().surface)
                        .border(currentTheme().border).cornerRadius(8).padding(12),
                    {.window = kWindows[window]});
}

static Element Count(SharedState<Signal> signal) {
    return Text(std::to_string(signal.get().taken) + " samples", currentTheme().caption,
                currentTheme().textSecondary);
}

static Element View(State<int> lines, State<int> window) {
    return Row(
        Modifier{}.fillMaxWidth(),
        Dropdown(lines, {"Signal and average", "Signal", "Average"}),
        Spacer(Modifier{}.weight(1.f)),
        SegmentedButtons(window, {"1 s", "2 s", "5 s"}));
}

static Element Controls(SharedState<bool> paused) {
    auto job = rememberSharedState(std::string("No job yet"));
    auto running = rememberSharedState(false);
    return Row(
        Modifier{}.fillMaxWidth(),
        Button(paused ? "Resume" : "Pause", Modifier{}.clickable([paused] { paused = !paused; })),
        Spacer(Modifier{}.size(12, 0)),
        Button(running ? "Working..." : "Start a slow job", Modifier{}.clickable([job, running] {
            if (running) return;
            running = true;
            // The thread may outlive the window: it holds nothing but the
            // shared states.
            std::thread([job, running] {
                for (int percent = 0; percent < 100; ++percent) {
                    job = std::to_string(percent) + "% done";
                    std::this_thread::sleep_for(std::chrono::milliseconds(30));
                }
                job = "Job finished";
                running = false;
            }).detach();
        })),
        Spacer(Modifier{}.size(12, 0)),
        Text(job.get(), currentTheme().body, currentTheme().textSecondary,
             Modifier{}.align(Modifier::Align::Center)));
}

static Element MainScreen(SharedState<Signal> signal, SharedState<bool> paused) {
    auto lines = rememberState(0);
    auto window = rememberState(2);
    // Keys for the whole window: Space pauses, 1, 2 and 5 pick the window.
    return Column(Modifier{}
                      .fillMaxWidth().fillMaxHeight().padding(24)
                      .shortcut(Key::Space, [paused] { paused = !paused; })
                      .shortcut(Char{'1'}, [window] { window = 0; })
                      .shortcut(Char{'2'}, [window] { window = 1; })
                      .shortcut(Char{'5'}, [window] { window = 2; }),
                  Text("Live data", currentTheme().title),
                  Composable(Count, signal),
                  Text("Space pauses. 1, 2 and 5 pick the window.", currentTheme().caption,
                       currentTheme().textSecondary),
                  Spacer(Modifier{}.size(0, 12)),
                  Composable(View, lines, window),
                  Spacer(Modifier{}.size(0, 12)),
                  Composable(Plot, signal, lines, window),
                  Spacer(Modifier{}.size(0, 12)),
                  Composable(Controls, paused));
}

int main(int argc, char** argv) {
    const bool vulkan = argc > 1 && std::strcmp(argv[1], "--vulkan") == 0;
    const SharedState<Signal> signal;
    const SharedState<bool> paused(false);
    std::atomic<bool> stop{false};
    std::thread worker([&] { Measure(signal, paused, stop); });
    // --screenshot FILE draws the window into a PNG file after five seconds of
    // signal, with no window.
    int code = 0;
    if (argc > 2 && std::strcmp(argv[1], "--screenshot") == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5200));
        paused = true;
        code = saveScreenshot(elementRoot(MainScreen, signal, paused), 760, 520, argv[2]) ? 0 : 1;
    } else {
        code = App(Modifier{}.title("Miune live data").size(760, 520)
                             .backend(vulkan ? Backend::Vulkan : Backend::D2D),
                         elementRoot(MainScreen, signal, paused)).run();
    }
    stop = true;
    worker.join();
    return code;
}
