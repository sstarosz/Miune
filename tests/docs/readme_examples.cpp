// Miune — the C++ examples of README.md, compiled as they stand there. Each
// "readme/<name>.inc" is the text of the example ```cpp <name>; around it is
// what an app would have declared. Nothing here runs.

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <print>
#include <ranges>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using namespace std::chrono_literals;

namespace {

// ---- what the examples take from their app ----

struct Simulator {
    template <typename Command>
    void send(Command) {}
    double gain() const { return 1; }
};
Simulator sim;

struct Ship {
    int id;
    std::string name;
};
Element ShipCard(const Ship& ship) { return Text(ship.name); }

Element MapView() { return Text("map"); }
Element DynamicsView() { return Text("dynamics"); }
Element MainScreen() { return Text("main"); }

// ---- features ----

namespace counter {
#include "readme/counter.inc"
}

Element hover(State<std::string> marked, std::string id, Color mark, std::string name,
              std::string value) {
    return
#include "readme/hover.inc"
        ;
}

namespace copy {
#include "readme/copy.inc"
}

Element spacing(State<std::string> name) {
    return
#include "readme/spacing.inc"
        ;
}

Element layers(std::vector<PlotSeries> series, std::function<void()> toggleGrid) {
    return
#include "readme/layers.inc"
        ;
}

Element buttons(std::function<void()> play, std::function<void()> step,
                std::function<void()> follow, std::function<void()> save, bool following,
                bool changed) {
    return
#include "readme/buttons.inc"
        ;
}

Element grid(std::vector<Ship> ships) {
    return
#include "readme/grid.inc"
        ;
}

Element sidePanel(State<bool> settingsOpen) {
    const auto Content = [](Modifier m) { return Box(std::move(m), Text("content")); };
    const auto SettingsForm = [] { return Text("settings"); };
    return
#include "readme/side-panel.inc"
        ;
}

Element checkbox(State<bool> showModel, State<bool> smoothing, bool hasData) {
    struct ShowRun {
        int id;
        bool on;
    };
    struct Run {
        bool shown = true;
        std::string name;
    };
    const Run run;
    const int id = 1;
    return Column(
#include "readme/checkbox.inc"
    );
}

Element switches(State<bool> darkMode, State<bool> smoothing, bool hasData) {
    struct RunEngine {
        bool on;
    };
    struct Engine {
        bool running() const { return true; }
    };
    const Engine engine;
    static constexpr auto send = [](RunEngine) {};
    return Column(
#include "readme/switch.inc"
    );
}

Element sliders(State<float> volume, State<double> speed, bool hasData) {
    struct SetPower {
        double percent;
    };
    struct Engine {
        double power() const { return 40; }
    };
    const Engine engine;
    static constexpr auto send = [](SetPower) {};
    return Column(
#include "readme/slider.inc"
    );
}

Element numberField(State<double> rate) {
    struct SetGain {
        double gain;
    };
    return Column(
#include "readme/number-field.inc"
    );
}

Element menus(std::function<void()> save, bool changed, State<bool> gridShown,
              std::function<void()> askDelete, std::string name, std::function<void()> rename) {
    return Column(
#include "readme/menus.inc"
    );
}

Element menuBar(std::function<void()> save, std::function<void()> close, State<bool> gridShown) {
    return Column(
#include "readme/menu-bar.inc"
    );
}

Element dialog(State<bool> asking, std::function<void()> deleteRoute) {
    return Column(
#include "readme/dialog.inc"
    );
}

Element longText(std::string note) {
    struct File {
        std::string name;
        std::string size;
    };
    const File file;
    return Column(
#include "readme/long-text.inc"
    );
}

Element argumentOrder(State<float> speed) {
    const auto reset = [speed] { speed = 0; };
    return
#include "readme/argument-order.inc"
        ;
}

// ---- quick tour ----

namespace quick_tour {
#include "readme/quick-tour.inc"
}

namespace value_that_may_be_missing {
#include "readme/value-that-may-be-missing.inc"
}

Element listOfChosenItems(State<std::vector<Ship>> ships) {
    const auto IsMoving = [](const Ship&) { return true; };
    const auto ShipRow = ShipCard;
    return
#include "readme/list-of-chosen-items.inc"
        ;
}

namespace section_coroutine {
#include "readme/section-coroutine.inc"
Element start(State<int> selected, State<int> shown) {
#include "readme/start-section-coroutine.inc"
    return Text("list");
}
}

// ---- text, state, sections ----

Element textAndHeadings() {
    struct {
        double celsius = 0;
        double volts = 0;
    } now;
    return
#include "readme/text-and-headings.inc"
}

struct Track {
    std::string name;
};

void readingAState(State<int> count, State<Track> track) {
#include "readme/reading-a-state.inc"
}

void wordsOfAState(State<Track> track) {
    struct Choice {
        int speed = 1;
    };
    const State<Choice> choice{Choice{}};
#include "readme/words-of-a-state.inc"
}

namespace sections {
#include "readme/sections.inc"
}

Element whatASectionKeeps() {
    enum class Page { map };
    struct View {};
    struct Engine {
        explicit Engine(const std::vector<int>&) {}
    };
    const auto loadItems = [] { return std::vector<int>{1, 2, 3}; };
    const auto file = watch(std::string("hel.chart"));
    const auto loadChart = [](const std::string& path, int zoom) { return path.size() * zoom; };
#include "readme/what-a-section-keeps.inc"
    return Text("page");
}

namespace animation {
#include "readme/animation.inc"
}

namespace theme {
Element MainScreen() { return Text("main"); }
namespace following {
Theme NightRed() { return Theme::Dark(); }
#include "readme/theme-system.inc"
}
#include "readme/theme.inc"
}

// ---- testing ----

namespace headless {
#include "readme/scene-section.inc"
void test() {
#include "readme/scene.inc"
}
}

void offscreenPicture() {
#include "readme/offscreen-picture.inc"
}

// ---- input, lists, options ----

namespace text_field {
#include "readme/text-field.inc"
}

namespace shortcuts {
#include "readme/shortcuts.inc"
}

Element lazyColumn(State<int> selected) {
    return
#include "readme/lazy-column.inc"
        ;
}

namespace options {
#include "readme/options.inc"
}

Element optionsFromAList() {
    struct Ship {
        int id;
        std::string name;
    };
    const std::vector<Ship> ships{{1, "Ferry"}};
    const std::vector<std::string> units{"kn", "m/s"};
#include "readme/options-from-a-list.inc"
    return Element::none();
}

void optionsWithAFunction() {
    enum class Speed { real, ten };
    struct SetSpeed {
        Speed speed;
    };
    struct Status {
        Speed speed = Speed::real;
    };
    struct {
        Status status() const { return {}; }
        void send(SetSpeed) {}
    } static sim;
#include "readme/options-with-a-function.inc"
}

Element tabs() {
#include "readme/tabs.inc"
}

Element ShipMap(const std::vector<Ship>& ships, State<int> selected) {
    return Text("{} ships, {}", ships.size(), selected);
}

Element tabWithArguments(const std::vector<Ship>& ships, State<int> selected) {
    enum class Page { map };
    return Tabs(State<Page>(Page::map),
#include "readme/tab-with-arguments.inc"
    );
}

enum class Units { metres, miles };
Element UnitsForm(State<Units>) { return Text("units"); }

Element sidePanelWithArguments(State<bool> settingsOpen, State<Units> units) {
    return
#include "readme/side-panel-with-arguments.inc"
        ;
}

// ---- pictures and drawing ----

namespace image {
#include "readme/image.inc"
}

namespace draw_area {
#include "readme/draw-area.inc"
}

namespace transform {
#include "readme/transform.inc"
}

namespace strokes {
#include "readme/strokes.inc"
}

namespace mesh {
std::vector<Point> coast() { return {}; }
std::vector<Point> lake() { return {}; }
std::vector<Point> island() { return {}; }
#include "readme/mesh.inc"
}

// ---- split ----
Element split() {
    const auto FileList = [] { return Text("files"); };
    const auto Editor = [] { return Text("text"); };
    const auto Log = [] { return Text("log"); };
#include "readme/split.inc"
}

// ---- plots and tables ----

namespace line_plot {
#include "readme/line-plot.inc"
void data(double seconds, double degrees) {
#include "readme/line-plot-data.inc"
}
}

Element plotToggle(std::vector<PlotPoint> rudder, std::vector<PlotPoint> heading) {
#include "readme/plot-toggle.inc"
}

void plotBand(Modifier m) {
#include "readme/plot-band.inc"
}

namespace table_objects {
enum class Quality { Draft, Good };
std::string qualityName(Quality quality) { return quality == Quality::Good ? "good" : "draft"; }

#include "readme/recording.inc"

Element table(const std::vector<Recording>& recordings) {
#include "readme/table-objects.inc"
}

#include "readme/table-cell-style.inc"

Element styledTable(const std::vector<Recording>& recordings) {
#include "readme/table-styles.inc"
}
} // namespace table_objects

Element table() {
    return
#include "readme/table.inc"
        ;
}

// ---- pointer ----

namespace pointer_input {
#include "readme/pointer-input.inc"
}

Element cursor(std::function<void(DrawScope&)> draw) {
#include "readme/cursor.inc"
    return Element::none();
}

Element tooltip() {
    return
#include "readme/tooltip.inc"
        ;
}

// ---- threads, command line, classic API ----

namespace section_thread {
struct Reading {
    double celsius = 0;
};
void addSample(Reading&) {}
void save(const Reading&) {}
#include "readme/section-thread.inc"
}

namespace section_thread_without_a_value {
struct Sample {};
void save(const std::vector<Sample>&) {}
#include "readme/section-thread-without-a-value.inc"
}

namespace prepared_section_thread {
void writePart(const std::string&, int) {}
#include "readme/prepared-section-thread.inc"
}

namespace cross_thread_state {
float readSensor() { return 1; }
#include "readme/cross-thread-state.inc"
}

int arguments(int argc, char** argv) {
#include "readme/arguments.inc"
    return 0;
}

namespace classic_api {
#include "readme/classic-api.inc"
}

} // namespace
