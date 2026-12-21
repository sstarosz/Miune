// Miune — pictures of the widgets, drawn with no window.
//
//   miune_screenshots --out shots            every scene, as shots/<name>.png
//   miune_screenshots --only tabs --scale 1  one scene, one pixel a DIP
//   miune_screenshots --list                 the names
//
// Each scene shows one kind of element the way an app would use it. A pull
// request that adds or changes an element adds or changes its scene, and puts
// the picture in its description.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "miune/backend/win32/offscreen.hpp"
#include "miune/core/arguments.hpp"
#include "miune/core/png.hpp"
#include "miune/miune.hpp"

// The examples, without their window hosts. Each one is a whole program in one
// file, so each goes into a namespace of its own.
#define MIUNE_EXAMPLE_UI_ONLY
namespace demo_example {
#include "../demo/main.cpp"
}
namespace drawing_example {
#include "../drawing/main.cpp"
}
namespace live_example {
#include "../live/main.cpp"
}

using namespace miune;

namespace {

struct Scene {
    std::string name;
    int width = 480;
    int height = 240;
    std::function<Element()> content;
    // Input before the picture, such as a hover that shows a tooltip.
    std::function<void(OffscreenView&)> act;
    // False for an example, which is a whole window and brings its own background.
    bool framed = true;
};

// Every scene on the window background, with some room around it.
Element Framed(const std::function<Element()>& content) {
    return Box(
        Modifier{}.fillMaxWidth().fillMaxHeight().padding(16).background(currentTheme().background),
        content());
}

// A sine run for comparing two runs: one series of a group.
PlotSeries Run(std::string label, std::string group, double amplitude, double lag) {
    PlotSeries s{.label = std::move(label), .group = std::move(group)};
    for (int i = 0; i <= 600; ++i) {
        const double t = i * 0.1;
        s.points.push_back({t, amplitude * std::sin((t - lag) * 2.0 * 3.14159265 / 30)});
    }
    return s;
}

PlotSeries Wave(std::string label, double amplitude, double period) {
    PlotSeries s{.label = std::move(label)};
    for (int i = 0; i <= 600; ++i) {
        const double t = i * 0.1;
        s.points.push_back({t, amplitude * std::sin(t * 2.0 * 3.14159265 / period)});
    }
    return s;
}

// A plot with a settings panel at its side, for the side panel scenes.
Element PlotWithSettings(SidePanelMode mode, bool open) {
    auto settingsOpen = rememberState(open);
    return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
               LinePlot({Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                        Modifier{}.weight(1).fillMaxHeight().padding(0, 0, 12, 0)),
               SidePanel(settingsOpen, {.title = "Settings", .width = 240, .mode = mode}, [] {
                   const Theme& t = currentTheme();
                   auto grid = rememberState(true);
                   auto smooth = rememberState(false);
                   auto window = rememberState(60.0);
                   auto row = [&t](const char* label, Element value) {
                       return Row(Modifier{}.fillMaxWidth().padding(0, 4),
                                  Text(label, t.body, t.textSecondary,
                                       Modifier{}.width(100).padding(0, 5, 0, 0)),
                                  std::move(value));
                   };
                   return Column(Modifier{}.fillMaxWidth(),
                                 row("Window", NumberField(window, {.unit = "s", .min = 5},
                                                         Modifier{}.width(90))),
                                 row("Show grid", Switch(grid)),
                                 row("Smoothing", Switch(smooth)));
               }));
}

// A card of the gallery in the grid scene: a colored picture, a title, a line.
Element Card(std::string title, std::string line, Color color) {
    const Theme& t = currentTheme();
    return Column(Modifier{}.background(t.surface).border(t.border).cornerRadius(8).padding(10),
                  DrawArea(Modifier{}.fillMaxWidth().height(70),
                           [color](DrawScope& d) {
                               const auto w = static_cast<float>(d.width());
                               const auto h = static_cast<float>(d.height());
                               d.fillRoundedRect(RectF{0.f, 0.f, w, h}, 6.f, color.withAlpha(60));
                               d.fillRoundedRect(RectF{10.f, h - 26.f, 40.f, 16.f}, 4.f, color);
                           }),
                  Spacer(Modifier{}.height(8)),
                  Text(title, t.label, t.text),
                  Text(line, t.caption, t.textSecondary));
}

enum class Page { map, dynamics, log };

// The live example with five seconds of its signal, measured by its own worker.
Element LiveExample() {
    using live_example::Signal;
    const SharedState<Signal> signal;
    const SharedState<bool> paused(false);
    std::atomic<bool> stop{false};
    std::thread worker([&] { live_example::Measure(signal, paused, stop); });
    std::this_thread::sleep_for(std::chrono::milliseconds(5200));
    stop = true;
    worker.join();
    paused = true;
    return Composable(live_example::MainScreen, signal, paused);
}

std::vector<Scene> Scenes() {
    return {
        {"example-demo", 860, 1140, [] { return Composable(demo_example::MiuneApp); }, {}, false},
        {"example-drawing",
         720,
         600,
         [] { return Composable(drawing_example::DrawingApp); },
         {},
         false},
        {"example-live", 760, 520, LiveExample, {}, false},
        {"tabs",
         480,
         200,
         [] {
             auto page = rememberState(Page::dynamics);
             return Tabs(page,
                         Tab(Page::map, "Map", [] { return Text("The map"); }),
                         Tab(Page::dynamics,
                             "Dynamics",
                             [] { return Text("Turning circles and zig-zags"); }),
                         Tab(Page::log, "Log", [] { return Text("The log"); }));
         }},
        {"choices",
         480,
         240,
         [] {
             enum class Speed { real, ten, hundred };
             enum class Mode { route, heading };
             const std::vector<std::string> units = {"m/s", "km/h", "kn"};
             auto speed = rememberState(Speed::ten);
             auto mode = rememberState(Mode::route);
             auto unit = rememberState(std::string("kn"));
             return Column(Modifier{}.fillMaxWidth(),
                           SegmentedButtons(speed,
                                            Option(Speed::real, "1x"),
                                            Option(Speed::ten, "10x"),
                                            Option(Speed::hundred, "100x")),
                           Spacer(Modifier{}.height(12)),
                           RadioGroup(mode,
                                      Option(Mode::route, "Follow the route"),
                                      Option(Mode::heading, "Hold the heading")),
                           Spacer(Modifier{}.height(12)),
                           Dropdown(unit, units, [](const std::string& u) { return u; },
                                    Modifier{}.width(160)));
         }},
        {"line-plot",
         560,
         280,
         [] {
             return LinePlot({Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                             Modifier{}.fillMaxWidth().fillMaxHeight());
         }},
        {"tooltip",
         420,
         160,
         [] {
             return Row(Modifier{}.fillMaxWidth(),
                        Text("Turn gain K'  "),
                        Box(Modifier{}.tooltip("How fast the turn rate grows per degree of "
                                               "rudder, in 1/s"),
                            Text("0.42")));
         },
         // Rest the pointer on the value until the tooltip shows.
         [](OffscreenView& v) {
             v.composer().handleMouseMove(16 + 100, 16 + 8);
             v.advance(0);
             v.advance(Composer::kTooltipDelayMs);
         }},
        {"plot-hide-series",
         560,
         280,
         [] {
             PlotSeries heading = Wave("Heading change", 20, 30);
             heading.visible = false;
             return LinePlot({Wave("Rudder", 35, 20), heading, Wave("Turn rate", 8, 25)},
                             Modifier{}.fillMaxWidth().fillMaxHeight(),
                             {.onToggle = [](std::size_t, bool) {}});
         },
         // The pointer over the hidden entry.
         [](OffscreenView& v) { v.composer().handleMouseMove(16 + 150, 16 + 8); }},
        {"table",
         480,
         200,
         [] {
             return Table({{"Zig-zag 10/10"},
                           {"Trial", TextAlign::End},
                           {"Model", TextAlign::End},
                           {"Difference", TextAlign::End}},
                          {{"First overshoot", "8.8°", "8.8°", "+0.0°"},
                           {"Second overshoot", "8.1°", "17.8°", "+9.7°"},
                           {"Time to first overshoot", "34 s", "54 s", "+20 s"}},
                          Modifier{}.fillMaxWidth());
         }},
        {"plot-second-axis",
         560,
         300,
         [] {
             PlotSeries rate = Wave("Turn rate", 1.2, 30);
             rate.axis = PlotAxis::Right;
             return LinePlot(
                 {Wave("Rudder", 35, 20), rate},
                 Modifier{}.fillMaxWidth().fillMaxHeight(),
                 {.xTitle = "Time (s)", .yTitle = "Angle (°)", .y2Title = "Turn rate (°/s)"});
         }},
        {"plot-markers", 560, 280,
         [] {
             return LinePlot(
                 {Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                 Modifier{}.fillMaxWidth().fillMaxHeight(),
                 {.markers = {{.x = 8, .label = "1", .color = currentTheme().textSecondary},
                              {.x = 31, .label = "2", .color = currentTheme().textSecondary},
                              {.x = 17.5, .label = "17.5 s", .color = currentTheme().primary},
                              {.x = 45, .y = 35, .label = "Peak 35°"},
                              {.y = -30, .label = "Limit -30°", .color = Colors::danger}}});
         }},
        {"plot-dashed", 560, 280,
         [] {
             PlotSeries ordered = Wave("Ordered rudder", 35, 20);
             ordered.dash = {8, 5};
             PlotSeries actual = Wave("Actual rudder", 30, 20);
             return LinePlot({ordered, actual},
                             Modifier{}.fillMaxWidth().fillMaxHeight(),
                             {.xTitle = "Time (s)", .yTitle = "Angle (°)"});
         }},
        {"plot-marker-labels", 560, 460,
         [] {
             // Ten numbered events, the last two close together, and the time now.
             std::vector<PlotMarker> marks;
             const double at[] = {3, 8, 13, 18, 23, 28, 33, 38, 43, 44};
             for (int i = 0; i < 10; ++i)
                 marks.push_back({.x = at[i], .label = std::to_string(i + 1),
                                  .color = currentTheme().textSecondary});
             marks.push_back({.x = 50, .label = "now", .color = currentTheme().primary});
             const auto plot = [&](PlotMarkerLabels where) {
                 return LinePlot({Wave("Rudder", 20, 10), Wave("Heading change", 10, 20)},
                                 Modifier{}.fillMaxWidth().weight(1),
                                 {.yTitle = where == PlotMarkerLabels::Inside ? "Inside" : "Above",
                                  .markers = marks,
                                  .markerLabels = where});
             };
             return Column(Modifier{}.fillMaxWidth().fillMaxHeight(),
                           plot(PlotMarkerLabels::Inside), Spacer(Modifier{}.height(16)),
                           plot(PlotMarkerLabels::Above));
         }},
        {"plot-short-fixed-axis", 560, 170,
         [] {
             PlotSeries rudder = Wave("Rudder", 35, 20);
             rudder.axis = PlotAxis::Right;
             return LinePlot({Wave("Heading change", 60, 40), rudder},
                             Modifier{}.fillMaxWidth().fillMaxHeight(),
                             {.minY2 = -40, .maxY2 = 40});
         }},
        {"buttons", 520, 150,
         [] {
             const auto none = [] {};
             return Column(
                 Modifier{}.fillMaxWidth(),
                 Row(Modifier{},
                     Button("Play", none),
                     Spacer(Modifier{}.width(8)),
                     Button("Step", none, ButtonStyle::Secondary),
                     Spacer(Modifier{}.width(8)),
                     Button("Reset", none, ButtonStyle::Text),
                     Spacer(Modifier{}.width(8)),
                     Button("Save", none, {.enabled = false}),
                     Spacer(Modifier{}.width(8)),
                     Button("Undo", none, {.style = ButtonStyle::Secondary, .enabled = false})),
                 Spacer(Modifier{}.height(16)),
                 Row(Modifier{},
                     Button("Whole route", none,
                            {.style = ButtonStyle::Secondary, .selected = true}),
                     Spacer(Modifier{}.width(4)),
                     Button("Follow ship", none, ButtonStyle::Secondary),
                     Spacer(Modifier{}.width(16)),
                     Button("Hovered", none, ButtonStyle::Text)));
         },
         // The pointer over the last button.
         [](OffscreenView& v) { v.composer().handleMouseMove(262, 77); }},
        {"box-overlay", 640, 300,
         [] {
             const Theme& t = currentTheme();
             return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                        Column(Modifier{}.width(140),
                               Text("Trial 3"),
                               Text("Zig-zag 10/10", t.caption, t.textSecondary)),
                        Box(Modifier{}.weight(1).fillMaxHeight(),
                            LinePlot({Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                                     Modifier{}.fillMaxWidth().fillMaxHeight()),
                            // As high as the legend row, so it covers no data.
                            Button("Grid", [] {},
                                   {.style = ButtonStyle::Secondary, .selected = true},
                                   Modifier{}.align(Alignment::TopEnd).height(22))));
         }},
        {"number-field", 420, 170,
         [] {
             const Theme& t = currentTheme();
             auto rate = rememberState(4.0);
             auto length = rememberState(110.0);
             auto row = [&t](const char* label, Element field) {
                 return Row(Modifier{}.fillMaxWidth().padding(0, 4),
                            Text(label, t.body, t.textSecondary, Modifier{}.width(130).padding(0, 5, 0, 0)),
                            std::move(field));
             };
             return Column(Modifier{}.fillMaxWidth(),
                           row("Length", NumberField(length, {.unit = "m", .min = 1, .decimals = 1})),
                           row("Rudder rate", NumberField(rate, {.unit = "°/s", .min = 1, .max = 10})));
         },
         // A rate out of the range typed into the second field.
         [](OffscreenView& v) {
             v.composer().handleKeyDown(Key::Tab);
             v.composer().handleKeyDown(Key::Tab);
             v.composer().handleKeyDown(Key::A, Mods::Ctrl);
             v.composer().handleText("12");
             v.advance(0);
         }},
        {"grid", 640, 340,
         [] {
             return ScrollColumn(
                 Modifier{}.fillMaxWidth().fillMaxHeight(),
                 Grid({.minCellWidth = 180, .spacing = 12},
                      Card("Tug", "32 m, twin screw", Color::fromHex(0xFF1565C0)),
                      Card("Ferry", "110 m, two rudders", Color::fromHex(0xFFE8710A)),
                      Card("Tanker", "245 m, single screw", Color::fromHex(0xFF2E7D32)),
                      Card("Pilot boat", "17 m, jet", Color::fromHex(0xFF8E24AA)),
                      Card("Research vessel", "68 m, azimuth", Color::fromHex(0xFF00838F))));
         }},
        {"plot-bands",
         640,
         300,
         [] {
             const Color rudder = currentTheme().primary;
             const Color heading = Color::fromHex(0xFFF47230);
             PlotSeries trialRudder = Run("Rudder", "Trial", 30, 0);
             PlotSeries trialHeading = Run("Heading", "Trial", 22, 4);
             PlotSeries modelRudder = Run("Rudder", "Model", 30, 0);
             PlotSeries modelHeading = Run("Heading", "Model", 18, 6);
             trialRudder.color = modelRudder.color = rudder;
             trialHeading.color = modelHeading.color = heading;
             modelRudder.dash = modelHeading.dash = {6, 4};
             return LinePlot(
                 {trialRudder, trialHeading, modelRudder, modelHeading},
                 Modifier{}.fillMaxWidth().fillMaxHeight(),
                 {.bands = {
                      {.from = modelHeading, .to = trialHeading, .label = "Difference"}}});
         }},
        {"checkbox", 360, 190,
         [] {
             const Theme& t = currentTheme();
             auto trial1 = rememberState(true);
             auto trial2 = rememberState(true);
             auto model = rememberState(false);
             auto smooth = rememberState(false);
             return Column(Modifier{}.fillMaxWidth(),
                           Text("Runs to show", t.label, t.text, Modifier{}.padding(0, 0, 0, 6)),
                           Checkbox(trial1, "Trial 1, zig-zag 10/10"),
                           Checkbox(trial2, "Trial 2, zig-zag 20/20"),
                           Checkbox(model, "Model"),
                           Checkbox(smooth, "Smoothing (no data yet)", {.enabled = false}));
         },
         // The pointer over the unchecked one.
         [](OffscreenView& v) { v.composer().handleMouseMove(30, 96); }},
        {"plot-marker-shapes", 560, 280,
         [] {
             const Color model = Color::fromHex(0xFFF47230);
             const Color danger = currentTheme().danger;
             PlotOptions o{.minY = -30, .maxY = 30};
             o.markers = {{.x = 7.5, .y = 20, .label = "Peak", .shape = MarkerShape::Circle},
                          {.x = 22.5, .y = -20, .label = "Overshoot", .color = danger,
                           .shape = MarkerShape::Cross},
                          {.x = 15, .y = 0, .label = "Execute", .shape = MarkerShape::Square},
                          {.x = 30, .y = 0, .label = "Model", .color = model,
                           .shape = MarkerShape::Diamond},
                          {.x = 45, .y = 0, .label = "Measured", .color = model,
                           .shape = MarkerShape::Triangle}};
             return LinePlot({Wave("Heading change", 20, 30)},
                             Modifier{}.fillMaxWidth().fillMaxHeight(), o);
         }},
        {"sidepanel-closed", 760, 320, [] { return PlotWithSettings(SidePanelMode::Docked, false); }},
        {"sidepanel-docked", 760, 320, [] { return PlotWithSettings(SidePanelMode::Docked, true); }},
        {"sidepanel-overlay", 760, 320,
         [] { return PlotWithSettings(SidePanelMode::Overlay, true); }},
        {"sidepanel-sliding", 760, 320,
         [] { return PlotWithSettings(SidePanelMode::Docked, false); },
         // Halfway out, after a click on the bar.
         [](OffscreenView& v) {
             v.composer().handleMouseMove(730, 160);
             v.composer().handleMouseDown(730, 160);
             v.composer().handleMouseUp(730, 160);
             v.advance(0);
             v.advance(0);
             v.advance(detail::kSidePanelSlideMs / 2);
         }},
        {"plot-band-sides", 640, 300,
         [] {
             const Theme& t = currentTheme();
             PlotSeries trialHeading = Run("Heading", "Trial", 22, 4);
             PlotSeries modelHeading = Run("Heading", "Model", 18, 6);
             trialHeading.color = modelHeading.color = t.text;
             modelHeading.dash = {6, 4};
             return LinePlot({trialHeading, modelHeading},
                             Modifier{}.fillMaxWidth().fillMaxHeight(),
                             {.bands = {{.from = modelHeading,
                                         .to = trialHeading,
                                         .above = {.color = t.danger, .label = "Model above"},
                                         .below = {.color = t.success, .label = "Model below"}}}});
         }},
    };
}

int Save(const Scene& scene, const std::filesystem::path& dir, float scale) {
    OffscreenView view(elementRoot([&scene] {
                           return scene.framed ? Framed(scene.content) : scene.content();
                       }),
                       scene.width,
                       scene.height,
                       scale);
    if (!view.ok()) {
        std::fprintf(stderr, "Direct2D is not available\n");
        return 1;
    }
    if (scene.act) scene.act(view);
    view.frame();
    for (const std::string& e : view.errors())
        std::fprintf(stderr, "%s: %s\n", scene.name.c_str(), e.c_str());
    const std::filesystem::path file = dir / (scene.name + ".png");
    std::string error;
    if (!savePng(view.picture(), file.string(), &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("%s\n", file.string().c_str());
    return view.errors().empty() ? 0 : 1;
}

} // namespace

struct Options {
    std::string out = "screenshots";
    std::string only;
    float scale = 2.f;
    bool list = false;
};

int main(int argc, char** argv) {
    Options o;
    Arguments args(o, "miune_screenshots", "Pictures of the Miune widgets, drawn with no window.");
    args.describe(o.out, "DIR", "where the pictures go");
    args.describe(o.only, "NAME", "only this scene");
    args.describe(o.scale, "pixels a DIP");
    args.describe(o.list, "print the names of the scenes");
    const auto parsed = args.parse(argc, argv);
    if (!parsed) {
        std::fprintf(stderr, "%s\n", parsed.error().c_str());
        return 2;
    }
    if (*parsed == Parsed::Help) {
        std::printf("%s", args.help().c_str());
        return 0;
    }
    const std::vector<Scene> scenes = Scenes();
    if (o.list) {
        for (const Scene& s : scenes) std::printf("%s\n", s.name.c_str());
        return 0;
    }
    std::filesystem::create_directories(o.out);
    int failed = 0, saved = 0;
    for (const Scene& s : scenes) {
        if (!o.only.empty() && s.name != o.only) continue;
        failed += Save(s, o.out, o.scale);
        ++saved;
    }
    if (saved == 0) {
        std::fprintf(stderr,
                     "No scene is called \"%s\". Run with --list to see them.\n",
                     o.only.c_str());
        return 2;
    }
    return failed == 0 ? 0 : 1;
}
