// Miune — live data from another thread.
//
// A worker thread measures a made-up signal a thousand times a second and
// publishes it through a SharedState. Writing it is all that the worker does
// about the UI: the window wakes up, and shows the newest samples once per
// frame. The button starts a slow job on a thread of its own, which reports
// back the same way.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "miune/backend/win32/app.hpp"
#include "miune/miune.hpp"

using namespace miune;

struct Signal {
    static constexpr std::size_t kShown = 3000;
    std::vector<float> samples;   // the newest kShown, from -1 to 1
    long long taken = 0;
};

static void Measure(const SharedState<Signal>& signal, const SharedState<bool>& paused,
                    const std::atomic<bool>& stop) {
    std::mt19937 random{1};
    std::normal_distribution<float> noise(0.f, 0.03f);
    float t = 0.f;
    for (auto next = std::chrono::steady_clock::now(); !stop;) {
        // Sleeping takes longer than a millisecond: catch up with the clock.
        std::vector<float> fresh;
        for (const auto now = std::chrono::steady_clock::now(); next <= now;
             next += std::chrono::milliseconds(1)) {
            if (paused) continue;
            t += 0.001f;
            fresh.push_back(0.6f * std::sin(t * 5.f) * std::cos(t * 0.7f) +
                            0.2f * std::sin(t * 23.f) + noise(random));
        }
        if (!fresh.empty())
            signal.update([&](Signal& s) {
                s.samples.insert(s.samples.end(), fresh.begin(), fresh.end());
                if (s.samples.size() > Signal::kShown)
                    s.samples.erase(s.samples.begin(), s.samples.end() - Signal::kShown);
                s.taken += static_cast<long long>(fresh.size());
            });
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static Element Plot(SharedState<Signal> signal) {
    return DrawArea(
        Modifier{}.fillMaxWidth().weight(1.f).background(currentTheme().surface)
            .border(currentTheme().border).cornerRadius(8),
        [signal](DrawScope& d) {
            const Theme t = currentTheme();
            const Signal s = signal;
            const float w = static_cast<float>(d.width()), h = static_cast<float>(d.height());
            d.fillRect({0, h / 2.f, w, 1}, t.border);
            std::vector<Point> line;
            const float first = static_cast<float>(Signal::kShown - s.samples.size());
            for (std::size_t i = 0; i < s.samples.size(); ++i)
                line.push_back({w * (first + static_cast<float>(i)) / Signal::kShown,
                                h / 2.f * (1.f - s.samples[i])});
            d.drawPolyline(line, t.primary, 1.5f);
            d.drawText(std::to_string(s.taken) + " samples", t.caption, t.textSecondary, 10, 6);
        });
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
    return Column(Modifier{}.fillMaxWidth().fillMaxHeight().padding(24),
                  Text("Live data", currentTheme().title),
                  Spacer(Modifier{}.size(0, 12)),
                  Composable(Plot, signal),
                  Spacer(Modifier{}.size(0, 12)),
                  Composable(Controls, paused));
}

int main(int argc, char** argv) {
    const bool vulkan = argc > 1 && std::strcmp(argv[1], "--vulkan") == 0;
    const SharedState<Signal> signal;
    const SharedState<bool> paused(false);
    std::atomic<bool> stop{false};
    std::thread worker([&] { Measure(signal, paused, stop); });
    const int code = App(Modifier{}.title("Miune live data").size(760, 480)
                             .backend(vulkan ? Backend::Vulkan : Backend::D2D),
                         elementRoot(MainScreen, signal, paused)).run();
    stop = true;
    worker.join();
    return code;
}
