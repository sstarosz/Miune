// Miune — pictures of the widgets, drawn with no window.
//
//   miune_screenshots --out shots            every scene, as shots/<name>.png
//   miune_screenshots --only tabs --scale 1  one scene, one pixel a DIP
//   miune_screenshots --list                 the names
//
// Each scene shows one kind of element the way an app would use it. A pull
// request that adds or changes an element adds or changes its scene, and puts
// the picture in its description.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "miune/backend/offscreen.hpp"
#include "miune/core/arguments.hpp"
#include "miune/core/png.hpp"
#include "miune/miune.hpp"

using namespace miune;
using namespace std::chrono_literals;

namespace {

struct Scene {
    std::string name;
    int width = 480;
    int height = 240;
    std::function<Element()> content;
    // Input before the picture, such as a hover that shows a tooltip.
    std::function<void(OffscreenView&)> act = {};
    WindowTheme theme = Theme::Light();
};

// A key press, and the frame that shows what it changed.
void Press(OffscreenView& view, Key key) {
    view.composer().handleKeyDown({.key = key});
    view.frame();
}

// Every scene with some room around it.
Element Framed(const std::function<Element()>& content) {
    return Box(Modifier{}.fillMaxWidth().fillMaxHeight().padding(16), content());
}

Theme NightRed() {
    Theme theme = Theme::Dark();
    theme.background = Color::fromHex(0xFF120808);
    theme.surface = Color::fromHex(0xFF1E0E0E);
    theme.primary = Color::fromHex(0xFFC23B2E);
    theme.text = Color::fromHex(0xFFF0887C);
    theme.textSecondary = Color::fromHex(0xFFA85A52);
    theme.border = Color::fromHex(0xFF4A2020);
    theme.trackOff = Color::fromHex(0xFF4A2020);
    theme.onPrimary = theme.background;
    return theme;
}

enum class Quality { Draft, Good, Final };

std::string qualityName(Quality quality) {
    switch (quality) {
    case Quality::Draft: return "Draft";
    case Quality::Good: return "Good";
    case Quality::Final: return "Final";
    }
    return {};
}

CellStyle qualityStyle(Quality quality) {
    if (quality != Quality::Draft) {
        return {};
    }
    const Theme& theme = currentTheme();
    return {.color = theme.danger,
            .background = theme.danger.withAlpha(30),
            .border = theme.danger.withAlpha(140)};
}

CellStyle takesStyle(int takes) {
    if (takes < 10) {
        return {};
    }
    return {.background = Color{255, 193, 7, 80}, .area = CellArea::WholeCell};
}

struct Recording {
    int id = 0;
    std::string name;
    Quality quality = Quality::Draft;
    int takes = 0;
    double minutes = 0;
};

RowStyle recordingStyle(const Recording& recording) {
    if (recording.quality != Quality::Final) {
        return {};
    }
    return {.background = currentTheme().success.withAlpha(36)};
}

std::vector<Recording> Recordings() {
    return {{1, "Rain on a tin roof", Quality::Final, 3, 12.4},
            {2, "Harbor at night", Quality::Good, 8, 48.0},
            {3, "Birds, early morning", Quality::Draft, 12, 95.5},
            {4, "Train leaving", Quality::Good, 2, 3.5},
            {5, "Steps in snow", Quality::Final, 5, 7.1},
            {6, "Market", Quality::Draft, 1, 26.0},
            {7, "Church bells", Quality::Good, 4, 9.8},
            {8, "Wind in the reeds", Quality::Final, 6, 31.2},
            {9, "Kitchen", Quality::Draft, 2, 15.3}};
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
    auto settingsOpen = watch(open);
    return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
               LinePlot({Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                        Modifier{}.weight(1).fillMaxHeight().padding(0, 0, 12, 0)),
               SidePanel(settingsOpen, {.title = "Settings", .width = 240, .mode = mode}, [] {
                   const Theme& t = currentTheme();
                   auto grid = watch(true);
                   auto smooth = watch(false);
                   auto window = watch(60.0);
                   auto row = [&t](const char* label, Element value) {
                       return Row(Modifier{}.fillMaxWidth().padding(0, 4),
                                  Text(label, {.color = t.textSecondary},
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

// The panes of the split scenes: the recordings, the one selected, its events.
Element RecordingList() {
    const Theme& t = currentTheme();
    return Column(Modifier{}.fillMaxWidth().fillMaxHeight().background(t.surface).padding(8),
                  Text("Recordings", {.font = t.labelFont, .color = t.textSecondary}, Modifier{}.padding(8, 4)),
                  ForEach(std::vector<std::string>{"Monday morning", "Monday evening", "Tuesday"},
                          keyedBy(std::identity{}),
                          [t](const std::string& name) -> Element {
                              const bool selected = name == "Monday evening";
                              return Row(Modifier{}
                                             .fillMaxWidth()
                                             .padding(8, 6)
                                             .cornerRadius(6)
                                             .background(selected ? t.primary.withAlpha(30)
                                                                  : Colors::transparent),
                                         Text(name));
                          }));
}
Element SpeedPlot() {
    return Box(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(currentTheme().surface).padding(10),
        LinePlot({Wave("Speed", 35, 20), Wave("Slope", 20, 30)},
                 Modifier{}.fillMaxWidth().fillMaxHeight()));
}
Element EventTable() {
    return Box(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(currentTheme().surface).padding(10),
        Table({{"Event"}, {"Time", TextAlign::End}},
              {{"Started", "0:12"}, {"Highest speed", "0:31"}, {"Stopped", "0:58"}},
              Modifier{}.fillMaxWidth()));
}

Element RecordingBrowser() {
    auto listWidth = watch(180);
    auto eventsHeight = watch(140);
    return SplitRow(Pane(listWidth, {.min = 120}, RecordingList),
                    Pane({.min = 200}, SplitColumn(Pane(SpeedPlot), Pane(eventsHeight, EventTable))));
}

// The bar, its color and the number move to what the chosen plan needs.
enum class Backup { Settings, Documents, Everything };

Element BackupCard() {
    const auto backup = watch(Backup::Settings);
    const Theme& theme = currentTheme();
    int gigabytes = 8;
    Color color = theme.success;
    if (backup.value() == Backup::Documents) {
        gigabytes = 46;
        color = theme.primary;
    } else if (backup.value() == Backup::Everything) {
        gigabytes = 93;
        color = theme.danger;
    }
    const auto used = animateTo(gigabytes, 300ms);
    const auto width = animateTo(static_cast<float>(gigabytes) / 100.f, 300ms);
    const auto shade = animateTo(color, 300ms);
    return Column(
        {.spacing = 16},
        Modifier{}.fillMaxWidth().background(theme.surface)
                  .cornerRadius(12).border(theme.border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Backup", {.font = theme.labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string(used.value()) + " of 100 GB", {.color = shade.value()})
        ),
        SegmentedButtons(backup,
                         Option(Backup::Settings, "Settings"),
                         Option(Backup::Documents, "Documents"),
                         Option(Backup::Everything, "Everything")),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(theme.trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(width.value()).height(10)
                          .background(shade.value()).cornerRadius(5))
        )
    );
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
                  Text(title, {.font = t.labelFont}),
                  Text(line, {.font = t.captionFont, .color = t.textSecondary}));
}

// A list of documents, each with a menu on a right click, and a question about one.
Element DocumentList(bool askDelete) {
    auto asking = watch(askDelete);
    const Theme t = currentTheme();
    const auto document = [&t, asking](const char* name, const char* size) {
        const auto none = [] {};
        return Row(Modifier{}
                       .fillMaxWidth()
                       .padding(12, 10)
                       .hoverBackground(t.text.withAlpha(14))
                       .contextMenu({MenuItem("Open", none),
                                     MenuItem("Copy...", none),
                                     MenuDivider(),
                                     MenuItem("Delete...", [asking] { asking = true; },
                                              {.shortcut = Key::Delete})}),
                   Text(name),
                   Spacer(Modifier{}.weight(1)),
                   Text(size, {.color = t.textSecondary}));
    };
    return Column(Modifier{}.fillMaxWidth().background(t.surface).border(t.border).cornerRadius(8),
                  Text("Documents", {.font = t.labelFont}, Modifier{}.padding(12, 10)),
                  document("Travel plan", "3 pages"),
                  document("Budget", "11 pages"),
                  document("Meeting notes", "2 pages"),
                  document("Annual report", "64 pages"),
                  Dialog(asking,
                         {.title = "Delete the document?"},
                         Text("\"Budget\" has 11 pages. This can't be undone."),
                         DialogButton("Cancel"),
                         DialogButton("Delete", [] {}, ButtonStyle::Danger)));
}

enum class Page { map, dynamics, log };

std::vector<Scene> Scenes() {
    return {
        {"title-and-text",
         320,
         130,
         [] {
             const double celsius = 21.46;
             const int volts = 12;
             return Column(Title("Device {}", 3), Spacer(Modifier{}.height(8)),
                           Text("{:.1f} °C at {} V", celsius, volts));
         }},
        {"tabs",
         480,
         200,
         [] {
             auto page = watch(Page::dynamics);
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
             auto speed = watch(Speed::ten);
             auto mode = watch(Mode::route);
             auto unit = watch(std::string("kn"));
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
             const auto showHeading = watch(false);
             PlotSeries heading = Wave("Heading change", 20, 30);
             heading.visible = showHeading;
             return LinePlot({Wave("Rudder", 35, 20), heading, Wave("Turn rate", 8, 25)},
                             Modifier{}.fillMaxWidth().fillMaxHeight());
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
        {"table-objects",
         560,
         250,
         [] {
             const auto opened = watch(std::optional<int>{2});
             return Table(opened,
                          Recordings(),
                          keyedBy(&Recording::id),
                          {.evenRows = currentTheme().text.withAlpha(10)},
                          styledBy(recordingStyle),
                          Modifier{}
                              .fillMaxWidth()
                              .fillMaxHeight()
                              .background(currentTheme().surface)
                              .border(currentTheme().border),
                          TableColumn("Name", &Recording::name),
                          TableColumn("Quality", &Recording::quality, qualityName, styledBy(qualityStyle)),
                          TableColumn("Takes", &Recording::takes, styledBy(takesStyle)),
                          TableColumn("Length (min)", &Recording::minutes, {.decimals = 1}));
         },
         // Sorted by length, the longest first, with the pointer over a row.
         [](OffscreenView& v) {
             for (int click = 0; click < 2; ++click) {
                 v.composer().handleMouseMove(490, 28);
                 v.composer().handleMouseDown(490, 28);
                 v.composer().handleMouseUp(490, 28);
                 v.advance(0);
             }
             v.composer().handleMouseMove(200, 150);
         }},
        {"plot-second-axis",
         560,
         300,
         [] {
             PlotSeries rate = Wave("Turn rate", 1.2, 30);
             rate.axis = PlotAxis::Right;
             return LinePlot(
                 {Wave("Rudder", 35, 20), rate},
                 {.xTitle = "Time (s)", .yTitle = "Angle (°)", .y2Title = "Turn rate (°/s)"},
                 Modifier{}.fillMaxWidth().fillMaxHeight());
         }},
        {"plot-markers", 560, 280,
         [] {
             return LinePlot(
                 {Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                 {.markers = {{.x = 8, .label = "1", .color = currentTheme().textSecondary},
                              {.x = 31, .label = "2", .color = currentTheme().textSecondary},
                              {.x = 17.5, .label = "17.5 s", .color = currentTheme().primary},
                              {.x = 45, .y = 35, .label = "Peak 35°"},
                              {.y = -30, .label = "Limit -30°", .color = Colors::danger}}},
                 Modifier{}.fillMaxWidth().fillMaxHeight());
         }},
        {"plot-dashed", 560, 280,
         [] {
             PlotSeries ordered = Wave("Ordered rudder", 35, 20);
             ordered.dash = {8, 5};
             PlotSeries actual = Wave("Actual rudder", 30, 20);
             return LinePlot({ordered, actual},
                             {.xTitle = "Time (s)", .yTitle = "Angle (°)"},
                             Modifier{}.fillMaxWidth().fillMaxHeight());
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
                                 {.yTitle = where == PlotMarkerLabels::Inside ? "Inside" : "Above",
                                  .markers = marks,
                                  .markerLabels = where},
                                 Modifier{}.fillMaxWidth().weight(1));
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
                             {.minY2 = -40, .maxY2 = 40},
                             Modifier{}.fillMaxWidth().fillMaxHeight());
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
                     Button("Delete", none, ButtonStyle::Danger),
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
        {"spacing", 420, 210,
         [] {
             auto name = watch(std::string("Ada"));
             return Column({.spacing = 12},
                           Modifier{}.fillMaxWidth(),
                           Text("Name", {.font = currentTheme().labelFont}),
                           TextField(name, Modifier{}.fillMaxWidth()),
                           If(name.value().empty(), Text("A name is needed")),
                           Text("Hello, {}", name),
                           Row({.spacing = 8},
                               Button("Save", [] {}),
                               Button("Cancel", [] {}, ButtonStyle::Secondary)));
         }},
        {"animate-to", 420, 132, BackupCard,
         [](OffscreenView& view) {   // caught on the way
             view.click(265, 64);
             view.advance(0);
             view.advance(80);
         }},
        {"switches", 320, 150,
         [] {
             auto grid = watch(true);
             auto smoothing = watch(false);
             const bool hasData = false;
             const auto setting = [](const char* label, Element control) {
                 return Row(Modifier{}.fillMaxWidth().padding(0, 6),
                            Text(label, Modifier{}.padding(0, 3)),
                            Spacer(Modifier{}.weight(1)),
                            std::move(control));
             };
             return Column(Modifier{}.fillMaxWidth(),
                           setting("Show grid", Switch(grid)),
                           setting("Smoothing", Switch(smoothing)),
                           setting("Follow the pointer", Switch(grid, {.enabled = hasData})));
         }},
        {"box-overlay", 640, 300,
         [] {
             const Theme& t = currentTheme();
             return Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
                        Column(Modifier{}.width(140),
                               Text("Trial 3"),
                               Text("Zig-zag 10/10",
                                    {.font = t.captionFont, .color = t.textSecondary})),
                        Box(Modifier{}.weight(1).fillMaxHeight(),
                            LinePlot({Wave("Rudder", 35, 20), Wave("Heading change", 20, 30)},
                                     Modifier{}.fillMaxWidth().fillMaxHeight()),
                            // As high as the legend row, so it covers no data.
                            Button("Grid", [] {},
                                   {.style = ButtonStyle::Secondary, .selected = true},
                                   Modifier{}.align(Alignment::TopEnd).height(22))));
         }},
        {"sliders", 420, 130,
         [] {
             auto volume = watch(0.3);
             auto speed = watch(2.5);
             const auto setting = [](const char* label, Element control, std::string value) {
                 return Row(Modifier{}.fillMaxWidth().padding(0, 6),
                            Text(label, Modifier{}.width(80)),
                            std::move(control),
                            Text(value, {.color = currentTheme().textSecondary},
                                 Modifier{}.width(80).padding(12, 0, 0, 0)));
             };
             return Column(Modifier{}.fillMaxWidth(),
                           setting("Volume", Slider(volume, Modifier{}.weight(1).padding(0, 4)),
                                   std::format("{:.0f}%", volume.value() * 100)),
                           setting("Speed",
                                   Slider(speed, {.min = 0.5, .max = 4, .step = 0.5},
                                          Modifier{}.weight(1).padding(0, 4)),
                                   std::format("{:.1f}x", speed.value())),
                           setting("Smoothing",
                                   Slider(volume, {.enabled = false},
                                          Modifier{}.weight(1).padding(0, 4)),
                                   "no data"));
         }},
        {"number-field", 420, 170,
         [] {
             const Theme& t = currentTheme();
             auto rate = watch(4.0);
             auto length = watch(110.0);
             auto row = [&t](const char* label, Element field) {
                 return Row(Modifier{}.fillMaxWidth().padding(0, 4),
                            Text(label, {.color = t.textSecondary},
                                 Modifier{}.width(130).padding(0, 5, 0, 0)),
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
        {"scrollbar-room",
         360,
         190,
         [] {
             const auto line = [](const std::string& name, const std::string& size) {
                 return Row(Modifier{}.fillMaxWidth().padding(8, 5),
                            Text(name),
                            Spacer(Modifier{}.weight(1)),
                            Text(size, {.color = currentTheme().textSecondary}));
             };
             return ScrollColumn(Modifier{}
                                     .fillMaxWidth()
                                     .fillMaxHeight()
                                     .background(currentTheme().surface)
                                     .border(currentTheme().border),
                                 line("Birds.wav", "95.5 MB"),
                                 line("Harbor.wav", "48.0 MB"),
                                 line("Kitchen.wav", "15.3 MB"),
                                 line("Market.wav", "26.0 MB"),
                                 line("Rain.wav", "12.4 MB"),
                                 line("Wind.wav", "31.2 MB"));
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
                 {.bands = {
                      {.from = modelHeading, .to = trialHeading, .label = "Difference"}}},
                 Modifier{}.fillMaxWidth().fillMaxHeight());
         }},
        {"dialog", 640, 320, [] { return DocumentList(true); }},
        {"dialog-form", 640, 320,
         [] {
             auto open = watch(true);
             auto name = watch(std::string("Travel plan (copy)"));
             auto comments = watch(true);
             return Box(Modifier{}.fillMaxWidth().fillMaxHeight(),
                        DocumentList(false),
                        Dialog(open,
                               {.title = "Copy the document", .width = 360},
                               Column({.spacing = 8}, Modifier{}.fillMaxWidth(),
                                      Text("Name", {.font = currentTheme().labelFont}),
                                      TextField(name, Modifier{}.fillMaxWidth()),
                                      Checkbox(comments, "With the comments")),
                               DialogButton("Cancel"),
                               DialogButton("Copy", [] {}, {.enabled = !name.value().empty()})));
         }},
        {"menu", 480, 260,
         [] {
             const auto none = [] {};
             auto grid = watch(true);
             auto names = watch(false);
             return Row(Modifier{},
                        MenuButton("Document",
                                   {MenuItem("New", none, {.shortcut = Mods::Ctrl + Key::N}),
                                    MenuItem("Save", none,
                                             {.shortcut = Mods::Ctrl + Key::S, .enabled = false}),
                                    MenuDivider(),
                                    MenuItem("Show grid", grid, {.shortcut = Key::G}),
                                    MenuItem("Show page numbers", names),
                                    MenuDivider(),
                                    MenuItem("Delete...", none, {.shortcut = Key::Delete})}));
         },
         // Opened, with the pointer over an item.
         [](OffscreenView& v) {
             v.click(16 + 30, 16 + 14);
             v.frame();
             v.composer().handleMouseMove(16 + 60, 16 + 130);
         }},
        {"menu-bar", 480, 260,
         [] {
             const auto none = [] {};
             auto dark = watch(false);
             return Column(
                 Modifier{}.fillMaxWidth(),
                 MenuBar(Menu("File",
                              {MenuItem("Save", none, {.shortcut = Mods::Ctrl + Key::S}),
                               MenuItem("Back to the saved text", none,
                                        {.shortcut = Mods::Ctrl + Key::R, .enabled = false}),
                               MenuDivider(),
                               MenuItem("Clear...", none)}),
                         Menu("View", {MenuItem("Dark", dark)}),
                         Menu("Help", {MenuItem("About", none)})));
         },
         // The first menu open, with the pointer over an item.
         [](OffscreenView& v) {
             v.click(16 + 20, 16 + 14);
             v.frame();
             v.composer().handleMouseMove(16 + 60, 16 + 45);
         }},
        {"context-menu", 640, 320, [] { return DocumentList(false); },
         // A right click on the second document.
         [](OffscreenView& v) {
             v.composer().handleMouseMove(230, 118);
             v.composer().handleMouseDown(230, 118, PointerButton::Right);
             v.composer().handleMouseUp(230, 118, PointerButton::Right);
             v.composer().handleMouseMove(250, 135);
         }},
        {"checkbox", 360, 190,
         [] {
             const Theme& t = currentTheme();
             auto trial1 = watch(true);
             auto trial2 = watch(true);
             auto model = watch(false);
             auto smooth = watch(false);
             return Column(Modifier{}.fillMaxWidth(),
                           Text("Runs to show", {.font = t.labelFont},
                                Modifier{}.padding(0, 0, 0, 6)),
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
                             o, Modifier{}.fillMaxWidth().fillMaxHeight());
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
        {"text-wrap", 640, 166,
         [] {
             const Theme& t = currentTheme();
             const auto card = [&t](const char* title, Element content) {
                 return Column(Modifier{}.weight(1).background(t.surface).border(t.border)
                                   .cornerRadius(8).padding(12),
                               Text(title, {.font = t.labelFont, .color = t.textSecondary}),
                               Spacer(Modifier{}.height(8)), std::move(content));
             };
             const auto file = [&t](const char* name, const char* size) {
                 return Row(Modifier{}.fillMaxWidth().padding(0, 3),
                            Text(name, {.maxLines = 1}, Modifier{}.weight(1)),
                            Text(size, {.color = t.textSecondary}, Modifier{}.padding(8, 0, 0, 0)));
             };
             const char* const note =
                 "Calm sea in the morning. The wind turned to the west after noon and grew to "
                 "six by the evening, so we came in early.";
             return Row(Modifier{}.fillMaxWidth(),
                        card("Wraps", Text("The ship keeps its heading until the next waypoint "
                                           "is reached. Then it turns, and the new leg begins.")),
                        Spacer(Modifier{}.width(12)),
                        card("One line",
                             Column(Modifier{}.fillMaxWidth(),
                                    file("harbour-approach-chart.png", "2 MB"),
                                    file("crew.csv", "4 KB"),
                                    file("voyage-2026-12-25-telemetry.csv", "38 MB"))),
                        Spacer(Modifier{}.width(12)),
                        card("Two lines", Text(note, {.maxLines = 2})));
         }},
        {"text-in-a-row", 640, 170,
         [] {
             const Theme& t = currentTheme();
             const auto message = [&t](Color color, const char* text, const char* action) {
                 return Row(Modifier{}.fillMaxWidth().background(t.surface).border(t.border)
                                .cornerRadius(8).padding(12).align(Modifier::Align::Center),
                            Box(Modifier{}.size(12, 12).cornerRadius(6).background(color)),
                            Text(text, Modifier{}.padding(12, 0)), Button(action));
             };
             const auto half = [&](Element content) {
                 return Column(Modifier{}.weight(1), std::move(content));
             };
             return Column(
                 Modifier{}.fillMaxWidth(),
                 Row(Modifier{}.fillMaxWidth(),
                     half(message(t.danger,
                                  "No position for ten seconds. The ship slows down until it is "
                                  "back.",
                                  "Stop")),
                     Spacer(Modifier{}.width(12)), half(message(t.success, "Saved", "Undo"))),
                 Spacer(Modifier{}.height(12)),
                 Text("Drag the chart to move it\nTurn the wheel to zoom",
                      {.color = t.textSecondary, .align = TextAlign::Center},
                      Modifier{}.fillMaxWidth()));
         }},
        {"split", 760, 400, RecordingBrowser},
        {"split-hidden", 760, 400,
         [] {
             auto listWidth = watch(180);
             auto eventsHeight = watch(140);
             return SplitRow(
                 Pane(listWidth, {.min = 120}, RecordingList),
                 Pane({.min = 200},
                      SplitColumn(Pane(SpeedPlot),
                                  Pane(eventsHeight, {.shown = false}, EventTable))));
         }},
        {"split-dragged", 760, 400, RecordingBrowser,
         // The divider of the list, held 100 to the right of where it was.
         [](OffscreenView& v) {
             v.composer().handleMouseMove(200, 120);
             v.composer().handleMouseDown(200, 120);
             v.composer().handleMouseMove(300, 120);
         }},
        {"plot-band-sides", 640, 300,
         [] {
             const Theme& t = currentTheme();
             PlotSeries trialHeading = Run("Heading", "Trial", 22, 4);
             PlotSeries modelHeading = Run("Heading", "Model", 18, 6);
             trialHeading.color = modelHeading.color = t.text;
             modelHeading.dash = {6, 4};
             return LinePlot({trialHeading, modelHeading},
                             {.bands = {{.from = modelHeading,
                                         .to = trialHeading,
                                         .above = {.color = t.danger, .label = "Model above"},
                                         .below = {.color = t.success, .label = "Model below"}}}},
                             Modifier{}.fillMaxWidth().fillMaxHeight());
         }},
        {"keyboard-focus",
         480,
         220,
         [] {
             // Cards in a list that scrolls: Tab goes to the one below the edge.
             const auto card = [](std::string name, std::string info) {
                 const Theme theme = currentTheme();
                 return Column(Modifier{}
                                   .fillMaxWidth()
                                   .padding(14, 10)
                                   .background(theme.surface)
                                   .cornerRadius(8)
                                   .border(theme.border)
                                   .clickable([] {}),
                               Text(std::move(name), {.font = theme.labelFont}),
                               Text(std::move(info), {.font = theme.captionFont,
                                                      .color = theme.textSecondary}));
             };
             return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight(),
                                 card("Kitchen", "21.5 degrees, two lamps on"),
                                 Spacer(Modifier{}.height(10)),
                                 card("Living room", "22.0 degrees, all off"),
                                 Spacer(Modifier{}.height(10)),
                                 card("Bedroom", "18.5 degrees, window open"),
                                 Spacer(Modifier{}.height(10)),
                                 card("Garage", "9.0 degrees, door closed"));
         },
         [](OffscreenView& view) {
             for (int press = 0; press < 4; ++press) Press(view, Key::Tab);
         }},
        {"keyboard-list",
         360,
         240,
         [] {
             auto selected = watch(2);
             return LazyColumn(
                 1000, 32, Modifier{}.fillMaxWidth().fillMaxHeight(), [selected](int item) {
                     const Theme theme = currentTheme();
                     return Box(Modifier{}
                                    .fillMaxWidth()
                                    .height(32)
                                    .padding(10, 7)
                                    .cornerRadius(6)
                                    .background(selected == item ? theme.primary.withAlpha(40)
                                                                 : theme.surface)
                                    .clickable([selected, item] { selected = item; }),
                                Text("Message " + std::to_string(item + 1)));
                 });
         },
         [](OffscreenView& view) {
             Press(view, Key::Tab);
             Press(view, Key::PageDown);
             for (int press = 0; press < 4; ++press) Press(view, Key::Down);
         }},
        {"theme",
         300,
         340,
         [] {
             auto grid = watch(true);
             auto volume = watch(0.6f);
             return Column(
                 {.spacing = 12},
                 Title("Settings"),
                 Dropdown(windowTheme(),
                          Modifier{}.fillMaxWidth(),
                          Option(Theme::System(), "As the system"),
                          Option(Theme::Light(), "Light"),
                          Option(Theme::Dark(), "Dark"),
                          Option(NightRed(), "Night, red")),
                 Checkbox(grid, "Show the grid"),
                 Slider(volume, Modifier{}.fillMaxWidth()),
                 Text("Used by the next start too", {.color = currentTheme().textSecondary}),
                 Row({.spacing = 8},
                     Button("Save"),
                     Button("Cancel", [] {}, ButtonStyle::Secondary)));
         },
         [](OffscreenView& view) {
             view.click(150, 70);
         },
         NightRed()},
    };
}

int Save(const Scene& scene, const std::filesystem::path& dir, float scale) {
    OffscreenView view(elementRoot([&scene] { return Framed(scene.content); }),
                       scene.width,
                       scene.height,
                       scale,
                       scene.theme);
    if (!view.ok()) {
        std::fprintf(stderr, "No canvas is available to draw with\n");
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
