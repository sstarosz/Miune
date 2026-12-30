// Miune — headless tests for LinePlot: axis ranges, ticks, the rolling window,
// gaps, and what it draws.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/plot.hpp"
#include "miune/core/state.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

namespace {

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

const double kNaN = std::numeric_limits<double>::quiet_NaN();
const double kInf = std::numeric_limits<double>::infinity();

bool near(double a, double b) {
    return std::abs(a - b) < 0.01;
}

struct RecordingCanvas : Canvas {
    struct Line {
        std::vector<Point> pts;
        Color color;
        float width;
    };
    struct Label {
        std::string text;
        int x, y;
    };
    std::vector<Line> lines;
    std::vector<Label> texts;
    std::vector<Point> points;
    bool sane = true; // only finite coordinates, of a reasonable size

    void see(const std::vector<Point>& pts) {
        for (const Point& p : pts) sane = sane && std::abs(p.x) < 2e4f && std::abs(p.y) < 2e4f;
    }
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect& r, Color) override {
        see({{static_cast<float>(r.x), static_cast<float>(r.y)},
             {static_cast<float>(r.w), static_cast<float>(r.h)}});
    }
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view t, const Font&, Color, int x, int y) override {
        texts.push_back({std::string(t), x, y});
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, float w) override {
        see(pts);
        lines.push_back({pts, c, w});
    }
    struct Fill {
        std::vector<Point> pts;
        Color color;
    };
    std::vector<Fill> fills;
    void fillPolygon(const std::vector<Point>& pts, Color c) override {
        see(pts);
        fills.push_back({pts, c});
    }
    void drawPoints(const std::vector<Point>& pts, Color, float) override {
        see(pts);
        points.insert(points.end(), pts.begin(), pts.end());
    }

    // The labels of the axes, as " a b c": those in a row below the plot, or
    // above each other beside it.
    std::string axis(bool x) const {
        std::string s;
        int bottom = 0;
        for (const Label& l : texts) bottom = std::max(bottom, l.y);
        for (const Label& l : texts)
            if ((l.y == bottom) == x) s += " " + l.text;
        return s;
    }
};

// Draws one plot of w x h.
RecordingCanvas draw(std::vector<PlotSeries> series,
                     PlotOptions options = {},
                     int w = 400,
                     int h = 200) {
    RecordingCanvas cv;
    std::string error;
    Composer comp(
        elementRoot([&]() -> Element { return LinePlot(series, options, Modifier{}.size(w, h)); }));
    comp.setErrorHandler([&error](const std::string& e) { error = e; });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(w, h);
    comp.update();
    comp.draw(cv);
    CHECK(error.empty());
    CHECK(cv.sane);
    return cv;
}

PlotSeries ramp(double from, double to, double step = 1.0) {
    PlotSeries s;
    for (double x = from; x <= to; x += step) s.points.push_back({x, x});
    return s;
}

// ---------------------------------------------------------------------------

void test_steps_and_labels() {
    using namespace detail;
    CHECK(near(niceStep(1.0), 1) && near(niceStep(1.1), 2) && near(niceStep(3), 5));
    CHECK(near(niceStep(51), 100) && std::abs(niceStep(0.0011) - 0.002) < 1e-9);
    auto labels = [](PlotRange r, double step) {
        std::string s;
        for (const PlotTick& t : plotTicks(r, step)) s += " " + t.label;
        return s;
    };
    CHECK(labels({0, 10}, 5) == " 0 5 10");
    CHECK(labels({-0.31, 0.2}, 0.1) == " -0.3 -0.2 -0.1 0.0 0.1 0.2"); // no -0.0
    CHECK(labels({0, 0.05}, 0.02) == " 0.00 0.02 0.04");
    CHECK(labels({1'700'000'001, 1'700'000'011}, 5) == " 1700000005 1700000010");
    std::printf("ok: steps and labels\n");
}

void test_autoscale() {
    const RecordingCanvas cv = draw({ramp(3, 96)});
    CHECK(cv.axis(false) == " 0 20 40 60 80 100");    // out to whole steps
    CHECK(cv.axis(true).starts_with(" 20 40 60 80")); // x only to the data
    CHECK(cv.lines.size() == 1);
    const std::vector<Point>& line = cv.lines[0].pts;
    CHECK(line.front().x < 40.f && line.back().x > 380.f);
    CHECK(line.front().y > line.back().y); // up is up
    std::printf("ok: the axes follow the data\n");
}

void test_fixed_ends() {
    PlotSeries s{.points = {{0, 0}, {1, 1e9}, {2, -1e99}, {3, 5}}};
    CHECK(draw({s}, {.minY = -35, .maxY = 35}).axis(false) == " -30 -20 -10 0 10 20 30");
    CHECK(draw({ramp(3, 96)}, {.minY = -20}).axis(false).starts_with(" -20 0 20"));
    draw({s}, {.minY = 10, .maxY = -10}); // makes no sense: anything but a crash
    draw({s}, {.minY = kNaN, .maxY = kInf});
    CHECK(draw({ramp(0, 5)}, {.minY = 100}).axis(false).starts_with(" 100"));
    std::printf("ok: fixed ends of the y axis\n");
}

void test_window() {
    // Not full yet: fills up from the left.
    RecordingCanvas cv = draw({ramp(0, 10)}, {.window = 20});
    CHECK(near(detail::plotRangeX({ramp(0, 10)}, 20).hi, 20));
    CHECK(cv.lines.size() == 1 && cv.lines[0].pts.back().x < 250.f);
    // Full: the newest 20. Only what is in view sets the y axis, and the line
    // comes in from the left edge, between two points.
    const std::vector<PlotSeries> series{ramp(0.5, 100.5)};
    const detail::PlotRange r = detail::plotRangeX(series, 20.25);
    CHECK(near(r.lo, 80.25) && near(r.hi, 100.5));
    const auto pieces = detail::plotPieces(series[0].points, r.lo);
    CHECK(pieces.size() == 1 && near(pieces[0][0].x, 80.25) && near(pieces[0][0].y, 80.25));
    CHECK(near(pieces[0][1].x, 80.5));
    cv = draw(series, {.window = 20.25});
    CHECK(cv.axis(false).starts_with(" 80 "));
    // Time goes on while a series has no value.
    CHECK(near(detail::plotRangeX({{.points = {{0, 1}, {50, kNaN}}}}, 20).hi, 50));
    // A clock that counts seconds since 1970 is still exact.
    PlotSeries clock;
    for (int i = 0; i < 100; ++i) clock.points.push_back({1.7e9 + i * 0.01, i % 2 * 1.0});
    cv = draw({clock}, {.window = 0.5});
    CHECK(cv.lines.size() == 1 && cv.lines[0].pts.size() >= 50);
    std::printf("ok: rolling window\n");
}

void test_keep_last() {
    PlotSeries s = ramp(0, 100);
    s.keepLast(10);
    CHECK(s.points.size() == 12 && s.points.front().x == 89); // one older point
    s.keepLast(10);
    CHECK(s.points.size() == 12);
    s.points.push_back({kNaN, kNaN});
    s.keepLast(5);
    CHECK(s.points.size() == 8 && s.points.front().x == 94);
    s.keepLast(1000);
    CHECK(s.points.size() == 8);
    PlotSeries none;
    none.keepLast(1);
    none.points = {{kNaN, 0}};
    none.keepLast(1);
    CHECK(none.points.size() == 1);
    std::printf("ok: keepLast\n");
}

void test_gaps() {
    PlotSeries s{.points = {{0, 1}, {1, 2}, {2, kNaN}, {3, 3}, {4, kInf}, {5, 1}, {6, 2}}};
    const RecordingCanvas cv = draw({s});
    CHECK(cv.lines.size() == 2);
    CHECK(cv.points.size() == 1); // (3, 3) has no neighbors
    std::printf("ok: gaps\n");
}

void test_odd_data() {
    draw({});
    draw({PlotSeries{}});
    draw({PlotSeries{}}, {.window = 10});
    CHECK(draw({{.points = {{5, 7}}}}).points.size() == 1);
    CHECK(draw({{.points = {{0, 5}, {1, 5}}}}).lines.size() == 1); // flat
    draw({{.points = {{0, 0}, {1, 0}}}});
    draw({{.points = {{0, 1e9}, {1, 1e9 + 1e-7}}}});
    draw({{.points = {{-1e99, -1e99}, {1e99, 1e99}, {kInf, 0}, {0, -kInf}}}});
    draw({{.points = {{0, 1e-99}, {1e-99, 3e-320}}}});
    draw({{.points = {{5, 1}, {1, 2}, {9, 3}, {2, 4}}}}, {.window = 4}); // not by x
    draw({ramp(0, 10)}, {.window = -1});
    draw({ramp(0, 10)}, {.window = kNaN});
    for (int w : {1, 10, 30, 60})
        for (int h : {1, 10, 40, 60})
            draw({{.label = "label", .points = {{0, 0}, {1, 1}}}}, {}, w, h);
    std::printf("ok: odd data and small sizes\n");
}

// Many points cost no more than the plot is wide, but no peak gets lost.
void test_many_points() {
    PlotSeries s;
    for (int i = 0; i < 200000; ++i) s.points.push_back({i * 1.0, std::sin(i * 0.01)});
    s.points[123456].y = 50;
    const RecordingCanvas cv = draw({s});
    CHECK(cv.lines.size() == 1);
    const std::vector<Point>& line = cv.lines[0].pts;
    CHECK(line.size() > 400 && line.size() <= 4 * 2 * 400);
    const float peak =
        std::min_element(line.begin(), line.end(), [](Point a, Point b) { return a.y < b.y; })->y;
    CHECK(peak < 12.f); // at the top, where 50 is
    CHECK(std::is_sorted(line.begin(), line.end(), [](Point a, Point b) { return a.x < b.x; }));
    std::printf("ok: many points\n");
}

void test_labels_fit() {
    for (int w : {120, 200, 333, 800})
        for (double to : {7.0, 1234.0, 5e6}) {
            const RecordingCanvas cv = draw({{.points = {{0, 0}, {to, 1}}}}, {}, w, 150);
            int bottom = 0, end = -1;
            for (const auto& l : cv.texts) bottom = std::max(bottom, l.y);
            for (const auto& l : cv.texts) {
                const int right = l.x + static_cast<int>(l.text.size()) * 7;
                CHECK(l.x >= 0 && right <= w && l.y >= 0 && l.y + 14 <= 150);
                if (l.y != bottom) continue;
                CHECK(l.x > end); // does not touch the one before
                end = right;
            }
        }
    std::printf("ok: labels neither overlap nor stick out\n");
}

void test_hidden_series() {
    PlotSeries low = ramp(0, 10);
    low.label = "Low";
    PlotSeries high{.label = "High", .points = {{0, 500}, {10, 900}}, .visible = false};
    const RecordingCanvas cv = draw({low, high});
    CHECK(cv.lines.size() == 1);            // only "Low"
    CHECK(cv.axis(false).ends_with(" 10")); // "High" does not widen the y axis
    bool label = false;
    for (const auto& l : cv.texts) label = label || l.text == "High";
    CHECK(label); // still in the legend
    std::printf("ok: a hidden series keeps its legend entry\n");
}

static_assert(std::convertible_to<bool, PlotVisibility>);
static_assert(std::convertible_to<State<bool>, PlotVisibility>);
static_assert(!std::convertible_to<int, PlotVisibility>);
static_assert(!std::convertible_to<const char*, PlotVisibility>);

// The legend of a plot 400 by 200 with "Aa" at x 0 to 34 and "Bb" from 50.
struct LegendScene {
    RecordingCanvas canvas;
    Composer composer;

    explicit LegendScene(std::function<std::vector<PlotSeries>()> series)
        : composer(elementRoot([series = std::move(series)]() -> Element {
              return LinePlot(series(), Modifier{}.size(400, 200));
          })) {
        composer.setMeasureCanvas(&canvas);
        composer.setViewport(400, 200);
        frame();
    }
    void frame() {
        composer.update();
        canvas = RecordingCanvas{};
        composer.draw(canvas);
    }
    void click(int x, int y) {
        composer.handleMouseMove(x, y);
        composer.handleMouseDown(x, y);
        composer.handleMouseUp(x, y);
        frame();
    }
};

PlotSeries labeled(std::string label, PlotVisibility visible) {
    PlotSeries series = ramp(0, 10);
    series.label = std::move(label);
    series.visible = std::move(visible);
    return series;
}

void test_legend_switches_a_state() {
    const State<bool> showSecond{true};
    int composed = 0;
    LegendScene scene([&composed, showSecond] {
        ++composed;
        return std::vector{labeled("Aa", true), labeled("Bb", showSecond)};
    });
    CHECK(scene.canvas.lines.size() == 2);
    scene.click(60, 5);
    CHECK(!showSecond.value());
    CHECK(scene.canvas.lines.size() == 1);
    scene.click(60, 5);
    CHECK(showSecond.value());
    CHECK(scene.canvas.lines.size() == 2);
    scene.click(10, 5);    // an entry that nothing switches
    scene.click(200, 100); // the plot, not the legend
    CHECK(showSecond.value());
    CHECK(scene.canvas.lines.size() == 2);
    showSecond.set(false); // from elsewhere, such as a checkbox
    CHECK(scene.composer.needsRepaint());
    scene.frame();
    CHECK(scene.canvas.lines.size() == 1);
    CHECK(composed == 1); // only the plot itself draws again
    std::printf("ok: a click on the legend switches the series' state\n");
}

void test_legend_calls_back() {
    std::vector<bool> asked;
    bool shown = true;
    LegendScene scene([&asked, &shown] {
        const auto onChange = [&asked](bool on) { asked.push_back(on); };
        return std::vector{labeled("Aa", true), labeled("Bb", {shown, onChange})};
    });
    scene.click(60, 5);
    scene.click(60, 5);
    CHECK((asked == std::vector<bool>{false, false})); // shows only what it is given
    CHECK(scene.canvas.lines.size() == 2);
    std::printf("ok: a click on the legend asks the app for a change\n");
}

void test_axis_titles() {
    const PlotOptions titles{.xTitle = "Time (s)", .yTitle = "Angle (deg)"};
    const RecordingCanvas without = draw({ramp(0, 100)}, {}, 400, 200);
    const RecordingCanvas cv = draw({ramp(0, 100)}, titles, 400, 200);
    const auto find = [&](const std::string& text) -> const RecordingCanvas::Label* {
        for (const auto& l : cv.texts)
            if (l.text == text) return &l;
        return nullptr;
    };
    const auto* x = find("Time (s)");
    const auto* y = find("Angle (deg)");
    CHECK(x && y);
    if (!x || !y) return;
    // The y title at the top left, above every tick label.
    CHECK(y->x == 0 && y->y == 0);
    // The x title last, at the bottom, under the x labels, about in the middle.
    CHECK(x->y + 14 <= 200);
    int lowestTick = 0, highestTick = 200;
    for (const auto& l : cv.texts) {
        if (&l == x || &l == y) continue;
        lowestTick = std::max(lowestTick, l.y);
        highestTick = std::min(highestTick, l.y);
        CHECK(l.y > y->y + 14 / 2); // below the y title
    }
    CHECK(x->y >= lowestTick + 14);
    CHECK(std::abs(x->x + 4 * 7 - 200) < 40);
    // The tick labels are the same, in less room.
    CHECK(cv.texts.size() == without.texts.size() + 2);
    std::printf("ok: axis titles\n");
}

// The thin lines across the plot in a color: the markers.
std::vector<RectF> markers(std::vector<PlotMarker> list,
                           Color color = Theme::Light().text,
                           std::vector<test::DrawCall>* texts = nullptr) {
    test::Scene s(elementRoot([list]() -> Element {
                      return LinePlot({ramp(0, 100)}, {.markers = list}, Modifier{}.size(400, 200));
                  }),
                  400,
                  200);
    std::vector<RectF> found;
    for (const test::DrawCall& c : s.canvas.calls) {
        if (c.kind == test::DrawCall::Kind::FillRect && c.color == color && c.rect.w <= 1.f &&
            c.rect.h > 100.f)
            found.push_back(c.rect);
        if (texts && c.kind == test::DrawCall::Kind::Text && c.color == color) texts->push_back(c);
    }
    return found;
}

void test_markers() {
    CHECK(markers({}).empty());
    const auto at0 = markers({{.x = 0}});
    const auto at50 = markers({{.x = 50}});
    const auto at100 = markers({{.x = 100}});
    CHECK(at0.size() == 1 && at50.size() == 1 && at100.size() == 1);
    if (at0.size() == 1 && at50.size() == 1 && at100.size() == 1) {
        // Halfway along the x axis, by the plot's own scale.
        CHECK(std::abs(at50[0].x - (at0[0].x + at100[0].x) / 2.f) <= 1.f);
        CHECK(at0[0].x < at50[0].x && at50[0].x < at100[0].x);
    }
    CHECK(markers({{.x = -5}, {.x = 150}}).empty()); // outside the range shown
    // Several, each with its own color and label.
    const Color red = Colors::danger;
    std::vector<test::DrawCall> labels;
    const auto two = markers(
        {{.x = 20, .label = "1", .color = red}, {.x = 60, .label = "2", .color = red}, {.x = 40}},
        red,
        &labels);
    CHECK(two.size() == 2);
    CHECK(labels.size() == 2);
    if (two.size() == 2 && labels.size() == 2) {
        CHECK(labels[0].text == "1" && labels[0].rect.x > two[0].x); // right of its line
        CHECK(labels[1].text == "2" && labels[1].rect.x > two[1].x);
        CHECK(labels[0].rect.y <= two[0].y + 1.f); // at the top
    }
    CHECK(markers({{.x = 40}}).size() == 1); // the third, in the text color

    // A hidden one is not drawn, and the others stay.
    CHECK(markers({{.x = 50, .visible = false}}).empty());
    CHECK(markers({{.x = 50, .visible = false}, {.x = 60}}).size() == 1);
    // A label at the right end goes left of its line.
    std::vector<test::DrawCall> end;
    const auto last = markers({{.x = 100, .label = "end", .color = red}}, red, &end);
    CHECK(last.size() == 1 && end.size() == 1);
    if (last.size() == 1 && end.size() == 1) CHECK(end[0].rect.right() <= last[0].x);
    std::printf("ok: markers at x values\n");
}

// The calls of a plot with these markers, on a 0..100 ramp (y 0..100).
std::vector<test::DrawCall> markerCalls(std::vector<PlotMarker> list) {
    test::Scene s(elementRoot([list]() -> Element {
                      return LinePlot({ramp(0, 100)}, {.markers = list}, Modifier{}.size(400, 200));
                  }),
                  400,
                  200);
    return s.canvas.calls;
}

void test_horizontal_and_point_markers() {
    const Color red = Colors::danger;
    // A horizontal line: wide and one pixel tall, the label above its right end.
    const auto across = [&](double y) {
        std::vector<RectF> found;
        for (const test::DrawCall& c : markerCalls({{.y = y, .label = "L", .color = red}}))
            if (c.kind == test::DrawCall::Kind::FillRect && c.color == red && c.rect.h <= 1.f &&
                c.rect.w > 100.f)
                found.push_back(c.rect);
        return found;
    };
    const auto low = across(0), mid = across(50), high = across(100);
    CHECK(low.size() == 1 && mid.size() == 1 && high.size() == 1);
    if (low.size() == 1 && mid.size() == 1 && high.size() == 1) {
        CHECK(std::abs(mid[0].y - (low[0].y + high[0].y) / 2.f) <= 1.f);
        CHECK(high[0].y < mid[0].y && mid[0].y < low[0].y); // up is higher
    }
    CHECK(across(-5).empty() && across(150).empty());

    // A point: a dot at (x, y), its label above and right of it, and no line.
    const auto calls = markerCalls({{.x = 50, .y = 50, .label = "P", .color = red}});
    const test::DrawCall* dot = nullptr;
    const test::DrawCall* label = nullptr;
    int lines = 0;
    for (const test::DrawCall& c : calls) {
        if (c.kind == test::DrawCall::Kind::Points && c.color == red) dot = &c;
        if (c.kind == test::DrawCall::Kind::Text && c.text == "P") label = &c;
        if (c.kind == test::DrawCall::Kind::FillRect && c.color == red) ++lines;
    }
    CHECK(dot && dot->points.size() == 1);
    CHECK(lines == 0);
    if (dot && dot->points.size() == 1 && mid.size() == 1 && label) {
        const auto at50 = markers({{.x = 50}});
        if (at50.size() == 1) CHECK(std::abs(dot->points[0].x - at50[0].x) <= 1.f);
        CHECK(std::abs(dot->points[0].y - mid[0].y) <= 1.f);
        CHECK(label->rect.x > dot->points[0].x && label->rect.y < dot->points[0].y);
    }
    // Outside the y range, the point is left out.
    bool any = false;
    for (const test::DrawCall& c : markerCalls({{.x = 50, .y = 500, .color = red}}))
        any = any || (c.kind == test::DrawCall::Kind::Points && c.color == red);
    CHECK(!any);
    // Neither x nor y: nothing.
    CHECK(markerCalls({{.label = "none"}}).size() == markerCalls({}).size());
    std::printf("ok: horizontal lines and points\n");
}

// Labels above the plot: in a strip over the data area, apart from each other.
void test_marker_shapes() {
    const Color red = Colors::danger;
    // The calls in the marker's color, and their middle.
    const auto shape = [&](MarkerShape sh) {
        std::vector<test::DrawCall> mine;
        for (const test::DrawCall& c : markerCalls({{.x = 50, .y = 50, .color = red, .shape = sh}}))
            if (c.color == red) mine.push_back(c);
        return mine;
    };
    const auto middle = [](const std::vector<test::DrawCall>& calls) {
        float x = 0, y = 0;
        int n = 0;
        for (const auto& c : calls)
            for (const Point& p : c.points) {
                x += p.x;
                y += p.y;
                ++n;
            }
        return Point{x / static_cast<float>(n), y / static_cast<float>(n)};
    };
    const auto dot = shape(MarkerShape::Circle);
    CHECK(dot.size() == 1 && dot[0].kind == test::DrawCall::Kind::Points);
    const Point at = dot.empty() ? Point{} : dot[0].points[0];
    const auto cross = shape(MarkerShape::Cross);
    CHECK(cross.size() == 2 && cross[0].kind == test::DrawCall::Kind::Line);
    for (MarkerShape sh : {MarkerShape::Square, MarkerShape::Diamond, MarkerShape::Triangle}) {
        const auto calls = shape(sh);
        CHECK(calls.size() == 1 && calls[0].kind == test::DrawCall::Kind::Polygon);
    }
    CHECK(shape(MarkerShape::Square)[0].points.size() == 4);
    CHECK(shape(MarkerShape::Triangle)[0].points.size() == 3);
    for (MarkerShape sh : {MarkerShape::Cross, MarkerShape::Square, MarkerShape::Diamond}) {
        const Point m = middle(shape(sh));
        CHECK(std::abs(m.x - at.x) < 0.5f && std::abs(m.y - at.y) < 0.5f);
    }
    // Each on a backing in the window color, drawn first.
    const auto all = markerCalls({{.x = 50, .y = 50, .color = red, .shape = MarkerShape::Diamond}});
    std::size_t backing = all.size(), own = all.size();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].kind != test::DrawCall::Kind::Polygon) continue;
        if (all[i].color == red)
            own = i;
        else if (backing == all.size())
            backing = i;
    }
    CHECK(backing < own && own < all.size());
    // A line ignores the shape.
    int lines = 0;
    for (const test::DrawCall& c :
         markerCalls({{.x = 50, .color = red, .shape = MarkerShape::Cross}}))
        lines += c.kind == test::DrawCall::Kind::FillRect && c.color == red;
    CHECK(lines == 1);
    std::printf("ok: marker shapes\n");
}

void test_marker_labels_above() {
    const auto run = [](std::vector<PlotMarker> list, PlotMarkerLabels where) {
        test::Scene s(elementRoot([list, where]() -> Element {
                          return LinePlot({ramp(0, 100)}, {.markers = list, .markerLabels = where},
                                          Modifier{}.size(400, 200));
                      }),
                      400,
                      200);
        return s.canvas.calls;
    };
    const auto line = [](const std::vector<test::DrawCall>& calls) {
        for (const test::DrawCall& c : calls)
            if (c.kind == test::DrawCall::Kind::FillRect && c.color == Theme::Light().text &&
                c.rect.w <= 1.f && c.rect.h > 100.f)
                return c.rect;
        return RectF{};
    };
    const auto text = [](const std::vector<test::DrawCall>& calls, const std::string& t) {
        std::vector<test::DrawCall> found;
        for (const test::DrawCall& c : calls)
            if (c.kind == test::DrawCall::Kind::Text && c.text == t) found.push_back(c);
        return found;
    };
    const auto inside = run({{.x = 50, .label = "7"}}, PlotMarkerLabels::Inside);
    const auto above = run({{.x = 50, .label = "7"}}, PlotMarkerLabels::Above);
    const RectF in = line(inside), up = line(above);
    // The data area is one strip shorter, at the bottom where it was.
    CHECK(up.h > 0 && up.h < in.h && up.y > in.y);
    CHECK(std::abs(up.bottom() - in.bottom()) <= 1.f);
    const auto label = text(above, "7");
    CHECK(label.size() == 1);
    if (label.size() == 1) {
        CHECK(label[0].rect.bottom() <= up.y);   // above the data area
        CHECK(std::abs(label[0].rect.x + label[0].rect.w / 2 - up.x) <= 1.f);   // centered
    }
    // No backing behind it.
    int backings = 0;
    for (const test::DrawCall& c : above) backings += c.kind == test::DrawCall::Kind::FillRoundedRect;
    CHECK(backings == 0);
    // Two lines 1 apart: their labels do not overlap, and keep their order.
    const auto two = run({{.x = 50, .label = "1"}, {.x = 50.3, .label = "2"}}, PlotMarkerLabels::Above);
    const auto one = text(two, "1"), second = text(two, "2");
    CHECK(one.size() == 1 && second.size() == 1);
    if (one.size() == 1 && second.size() == 1) CHECK(one[0].rect.right() < second[0].rect.x);
    // At the right edge, the label stays inside the plot's width.
    const auto edge = run({{.x = 100, .label = "end"}}, PlotMarkerLabels::Above);
    const auto end = text(edge, "end");
    CHECK(end.size() == 1);
    if (end.size() == 1) CHECK(end[0].rect.right() <= line(edge).x + 1.f);
    std::printf("ok: marker labels above the plot\n");
}

void test_right_axis() {
    // Left: 0..100; right: 0..2, labels at the right edge.
    PlotSeries angle = ramp(0, 100, 10);
    PlotSeries rate{.label = "Rate",
                    .points = {{0, 0.1}, {50, 1.9}, {100, 1.0}},
                    .axis = PlotAxis::Right};
    const RecordingCanvas one = draw({angle});
    const RecordingCanvas cv = draw({angle, rate}, {.y2Title = "Rate (deg/s)"});
    std::string leftLabels, rightLabels;
    int bottom = 0;
    for (const auto& l : cv.texts) bottom = std::max(bottom, l.y);
    bool title = false, mark = false;
    for (const auto& l : cv.texts) {
        if (l.text == "Rate (deg/s)") {
            title = true;
            CHECK(l.x + static_cast<int>(l.text.size()) * 7 == 400);
        } else if (l.text == "R") {
            mark = true;
        } else if (l.y != bottom && l.text != "Rate") {
            (l.x > 200 ? rightLabels : leftLabels) += " " + l.text;
        }
    }
    CHECK(title && mark);
    CHECK(leftLabels == one.axis(false)); // the left axis is as without
    CHECK(rightLabels.starts_with(" 0.0") && rightLabels.ends_with(" 2.0"));
    for (const auto& l : cv.texts) CHECK(l.x + static_cast<int>(l.text.size()) * 7 <= 400);
    // The right line spans the whole height: 0.1 near the bottom, 1.9 near the top.
    CHECK(cv.lines.size() == 2);
    float lo = 1e9f, hi = -1e9f;
    for (const Point& p : cv.lines[1].pts) {
        lo = std::min(lo, p.y);
        hi = std::max(hi, p.y);
    }
    CHECK(hi - lo > 100.f);
    // No right series: no right title, nothing changes.
    const RecordingCanvas same = draw({angle}, {.y2Title = "Rate (deg/s)"});
    CHECK(same.texts.size() == one.texts.size());
    std::printf("ok: a second y axis on the right\n");
}

// A short plot with fixed ends that one nice step would overshoot, such as
// -40..40 when the step for its height is 100: still a label at each side of 0.
void test_short_fixed_range() {
    PlotSeries angle = ramp(0, 100, 10);
    PlotSeries rudder{.label = "Rudder",
                      .points = {{0, -35}, {50, 35}, {100, 0}},
                      .axis = PlotAxis::Right};
    const auto labels = [](const RecordingCanvas& cv, bool right) {
        std::vector<std::string> found;
        int bottom = 0;
        for (const auto& l : cv.texts) bottom = std::max(bottom, l.y);
        for (const auto& l : cv.texts)
            if (l.y != bottom && l.text != "Rudder" && l.text != "R" && (l.x > 200) == right)
                found.push_back(l.text);
        return found;
    };
    for (const int h : {90, 120, 200}) {
        const RecordingCanvas cv = draw({angle, rudder}, {.minY2 = -40, .maxY2 = 40}, 400, h);
        const auto right = labels(cv, true);
        CHECK(right.size() >= 2);
        CHECK(std::ranges::find(right, "0") != right.end());
        // The same on the left, with fixed ends there.
        const RecordingCanvas left = draw({angle}, {.minY = -40, .maxY = 40}, 400, h);
        CHECK(labels(left, false).size() >= 2);
    }
    std::printf("ok: a short plot with fixed ends keeps two labels or more\n");
}

// The lines a plot draws, with their style: the legend marks and the series.
std::vector<test::DrawCall> lineCalls(std::vector<PlotSeries> series) {
    test::Scene s(
        elementRoot([series]() -> Element { return LinePlot(series, Modifier{}.size(400, 200)); }),
        400,
        200);
    std::vector<test::DrawCall> found;
    for (const test::DrawCall& c : s.canvas.calls)
        if (c.kind == test::DrawCall::Kind::Line) found.push_back(c);
    return found;
}

void test_dashed_series() {
    PlotSeries solid = ramp(0, 100);
    solid.label = "Actual";
    PlotSeries dashed = ramp(0, 50);
    dashed.label = "Ordered";
    dashed.dash = {6, 4};
    const auto calls = lineCalls({solid, dashed});
    // The dashed series has the pattern; its legend mark shows two dashes and a
    // gap at the pattern's proportions. The solid series has no pattern.
    int line = 0, mark = 0, without = 0;
    for (const test::DrawCall& c : calls) {
        if (c.stroke.dash == std::vector<float>{6, 4}) {
            ++line;
        } else if (c.stroke.dash.size() == 2 && c.points.size() == 2) {
            ++mark;
            const float length = c.points[1].x - c.points[0].x;
            CHECK(std::abs(2 * c.stroke.dash[0] + c.stroke.dash[1] - length) < 0.01f);
            CHECK(std::abs(c.stroke.dash[0] / c.stroke.dash[1] - 1.5f) < 0.01f);
        } else if (c.stroke.dash.empty()) {
            ++without;
        }
    }
    CHECK(line == 1);    // the dashed series
    CHECK(mark == 1);    // its legend mark
    CHECK(without == 1); // the solid line
    // Without a dash, nothing changes: every line is solid.
    for (const test::DrawCall& c : lineCalls({solid})) CHECK(c.stroke.dash.empty());
    std::printf("ok: a dashed series\n");
}

void test_legend_and_colors() {
    std::vector<PlotSeries> series(8, ramp(0, 5));
    series[0].label = "Heading";
    series[2].color = Colors::black;
    series[2].width = 5.f;
    const RecordingCanvas cv = draw(series);
    CHECK(!cv.texts.empty() && cv.texts[0].text == "Heading");
    CHECK(cv.lines.size() == 8);
    CHECK(cv.lines[0].color == Theme::Light().primary);
    CHECK(cv.lines[2].color == Colors::black && cv.lines[2].width == 5.f);
    for (int i = 0; i < 6; ++i) CHECK(cv.lines[i].color != cv.lines[i + 1].color);
    CHECK(cv.lines[7].color == Theme::Light().textSecondary);
    CHECK(detail::plotColor(series[1], 1, Theme::Dark()) != cv.lines[1].color);
    std::printf("ok: legend and colors\n");
}

PlotSeries named(std::string label, double from, double to, double dy, std::string group = {}) {
    PlotSeries s;
    for (double x = from; x <= to; x += 1.0) s.points.push_back({x, x + dy});
    s.label = std::move(label);
    s.group = std::move(group);
    return s;
}

void test_bands() {
    // Between two series, over the x range they share, in a tint of `to`.
    PlotSeries model = named("model", 0, 10, 0);
    PlotSeries trial = named("trial", 4, 20, 5);
    RecordingCanvas cv =
        draw({model, trial}, {.bands = {{.from = model, .to = trial, .label = "Difference"}}});
    CHECK(cv.fills.size() == 1);
    // trial has no color of its own: the one of its place in the plot
    CHECK(cv.fills[0].color == cv.lines[1].color.withAlpha(detail::kBandAlpha));
    CHECK(cv.fills[0].pts.size() == 2 * 7); // x = 4..10, there and back
    float minX = 1e9f, maxX = -1e9f;
    for (const Point& p : cv.fills[0].pts) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
    }
    CHECK(near(minX, cv.lines[1].pts.front().x)); // where trial starts
    CHECK(near(maxX, cv.lines[0].pts.back().x));  // where model ends
    CHECK(std::ranges::any_of(cv.texts, [](const auto& l) { return l.text == "Difference"; }));

    trial.color = Colors::black;
    cv = draw({model, trial}, {.bands = {{.from = model, .to = trial}}});
    CHECK(cv.fills.size() == 1 && cv.fills[0].color == Colors::black.withAlpha(detail::kBandAlpha));

    // A hidden series draws no band, and no legend entry.
    model.visible = false;
    cv = draw({model, trial}, {.bands = {{.from = model, .to = trial, .label = "Difference"}}});
    CHECK(cv.fills.empty());
    CHECK(std::ranges::none_of(cv.texts, [](const auto& l) { return l.text == "Difference"; }));
    std::printf("ok: a band between two series\n");
}

void test_band_sides() {
    // A rising line that crosses a level one at x = 5.
    PlotSeries rising = named("model", 0, 10, 0);
    PlotSeries level;
    for (double x = 0; x <= 10; x += 1.0) level.points.push_back({x, 5});
    level.label = "trial";
    const PlotBand band{.from = rising,
                        .to = level,
                        .above = {.color = Colors::danger, .label = "Model above"},
                        .below = {.color = Colors::success, .label = "Model below"}};
    const RecordingCanvas cv = draw({rising, level}, {.bands = {band}});
    CHECK(cv.fills.size() == 2);
    if (cv.fills.size() == 2) {
        const auto& below = cv.fills[0];
        const auto& above = cv.fills[1];
        CHECK(below.color == Colors::success.withAlpha(detail::kBandAlpha));
        CHECK(above.color == Colors::danger.withAlpha(detail::kBandAlpha));
        float belowMax = -1e9f, aboveMin = 1e9f;
        for (const Point& p : below.pts) belowMax = std::max(belowMax, p.x);
        for (const Point& p : above.pts) aboveMin = std::min(aboveMin, p.x);
        CHECK(near(belowMax, aboveMin)); // they meet where the lines cross
        const float x0 = cv.lines[0].pts.front().x, x10 = cv.lines[0].pts.back().x;
        CHECK(near(belowMax, (x0 + x10) / 2.f));
    }
    const auto has = [&cv](const char* text) {
        return std::ranges::any_of(cv.texts, [text](const auto& l) { return l.text == text; });
    };
    CHECK(has("Model above") && has("Model below"));
    // A side without a color takes the band's tint.
    const RecordingCanvas plain =
        draw({rising, level}, {.bands = {{.from = rising, .to = level, .above = {.label = "Up"}}}});
    CHECK(plain.fills.size() == 2);
    if (plain.fills.size() == 2) CHECK(plain.fills[0].color == plain.fills[1].color);
    std::printf("ok: a band with a tint for each side\n");
}

// Whether the triangles that a canvas fills for these outlines cover a point.
bool covers(const std::vector<Mesh>& meshes, Point at) {
    const auto side = [&at](Point from, Point to) {
        return (to.x - from.x) * (at.y - from.y) - (to.y - from.y) * (at.x - from.x);
    };
    for (const Mesh& mesh : meshes) {
        if (mesh.empty()) continue;
        const auto& corners = mesh.vertices();
        const auto& order = mesh.indices();
        for (std::size_t i = 0; i + 2 < order.size(); i += 3) {
            const float first = side(corners[order[i]], corners[order[i + 1]]);
            const float second = side(corners[order[i + 1]], corners[order[i + 2]]);
            const float third = side(corners[order[i + 2]], corners[order[i]]);
            if ((first > 0 && second > 0 && third > 0) || (first < 0 && second < 0 && third < 0)) {
                return true;
            }
        }
    }
    return false;
}

void test_band_of_crossing_lines() {
    // Two waves that cross four times, in a band of one color.
    const auto wave = [](std::string label, double height, double lag) {
        PlotSeries series{.label = std::move(label)};
        for (double x = 0; x <= 60; x += 0.5) {
            series.points.push_back({x, height * std::sin((x - lag) * 2.0 * 3.14159265 / 30)});
        }
        return series;
    };
    const PlotSeries trial = wave("trial", 22, 4);
    const PlotSeries model = wave("model", 18, 6);
    const RecordingCanvas cv = draw({trial, model},
                                    {.bands = {{.from = model, .to = trial, .label = "Difference"}}});
    std::vector<Mesh> meshes;
    for (const auto& fill : cv.fills) {
        CHECK(fill.color == cv.fills.front().color);
        meshes.push_back(Mesh::polygon(fill.pts));
    }
    CHECK(cv.lines.size() == 2 && cv.lines[0].pts.size() == cv.lines[1].pts.size());
    int gaps = 0, spills = 0, checked = 0;
    for (std::size_t i = 1; i + 1 < cv.lines[0].pts.size(); ++i) {
        const Point one = cv.lines[0].pts[i], other = cv.lines[1].pts[i];
        const float top = std::min(one.y, other.y), bottom = std::max(one.y, other.y);
        if (bottom - top < 2.f) continue; // at a crossing
        const float x = one.x + 0.01f;    // off the edges between the triangles
        ++checked;
        gaps += !covers(meshes, {x, (top + bottom) / 2.f});
        spills += covers(meshes, {x, top - 2.f}) || covers(meshes, {x, bottom + 2.f});
    }
    CHECK(checked > 80);
    CHECK(gaps == 0);
    CHECK(spills == 0);
    // One entry in the legend, however many pieces.
    CHECK(std::ranges::count(cv.texts, std::string("Difference"), &RecordingCanvas::Label::text) == 1);
    std::printf("ok: a band of one color where its lines cross (%d gaps, %d spills)\n", gaps, spills);
}

void test_legend_groups() {
    std::vector<PlotSeries> series{named("Rudder", 0, 5, 0, "Trial"),
                                   named("Heading", 0, 5, 1, "Trial"),
                                   named("Rudder", 0, 5, 2, "Model"),
                                   named("Heading", 0, 5, 3, "Model")};
    const RecordingCanvas cv = draw(series, {}, 600);
    std::vector<std::string> legend;
    for (const auto& l : cv.texts)
        if (l.y == cv.texts[0].y) legend.push_back(l.text);
    CHECK((legend ==
           std::vector<std::string>{"Trial:", "Rudder", "Heading", "Model:", "Rudder", "Heading"}));
    std::printf("ok: the legend names each group once\n");
}

void test_follows_state() {
    State<PlotSeries> data = State(ramp(0, 10));
    RecordingCanvas cv;
    Composer comp([data](ComposeScope& s) { // the classic API, for once
        LinePlot(s, {data.value()}, Modifier{}.size(300, 150));
    });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(300, 150);
    CHECK(comp.update());
    comp.draw(cv);
    CHECK(cv.axis(false).ends_with(" 10"));
    cv.texts.clear();
    data = ramp(0, 100);
    CHECK(comp.update());
    comp.draw(cv);
    CHECK(cv.axis(false).ends_with(" 100"));
    CHECK(!comp.update());
    std::printf("ok: a State repaints the plot\n");
}

} // namespace

int main() {
    test_steps_and_labels();
    test_autoscale();
    test_fixed_ends();
    test_window();
    test_keep_last();
    test_gaps();
    test_odd_data();
    test_many_points();
    test_labels_fit();
    test_hidden_series();
    test_legend_switches_a_state();
    test_legend_calls_back();
    test_axis_titles();
    test_markers();
    test_horizontal_and_point_markers();
    test_marker_shapes();
    test_marker_labels_above();
    test_right_axis();
    test_short_fixed_range();
    test_dashed_series();
    test_legend_and_colors();
    test_bands();
    test_band_sides();
    test_band_of_crossing_lines();
    test_legend_groups();
    test_follows_state();
    std::printf("LinePlot tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
