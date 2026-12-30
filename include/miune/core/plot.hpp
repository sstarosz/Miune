// Miune — LinePlot: values over time (or over any other x) as lines, with axes.
#pragma once

#include <concepts>
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/color.hpp"
#include "miune/core/draw_scope.hpp"
#include "miune/core/element.hpp"
#include "miune/core/geometry.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/state.hpp"
#include "miune/core/stroke.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune { inline namespace v1 {

// Doubles, so that a time in seconds stays exact however long the app runs.
struct PlotPoint {
    double x = 0.0;
    double y = 0.0;

    bool operator==(const PlotPoint&) const = default;
};

// Which y axis a series is read against.
enum class PlotAxis { Left, Right };

// A mark on a LinePlot, with an optional short label. What is given says what
// is drawn:
//   {.x = 12}             a vertical line at x = 12, such as an event
//   {.y = 30}             a horizontal line at y = 30, such as a limit
//   {.x = 12, .y = 30}    a point at (12, 30), such as a peak
// A point has a shape, to tell kinds of points apart; lines ignore it.
enum class MarkerShape { Circle, Cross, Square, Diamond, Triangle };

struct PlotMarker {
    std::optional<double> x;
    std::optional<double> y;
    std::string label;            // none when empty
    std::optional<Color> color;   // default: the theme's text color
    PlotAxis axis = PlotAxis::Left;   // which y axis y is read against
    MarkerShape shape = MarkerShape::Circle; // of a point
    bool visible = true;
};

// Where the labels of vertical markers go: Inside the plot at its top edge, or
// in a strip Above it, clear of the lines.
enum class PlotMarkerLabels { Inside, Above };

// Whether a series is drawn. With a State, or with what to do on a change, the
// series' legend entry switches it on and off:
//
//   .visible = false
//   .visible = showRudder                                    // a State<bool>
//   .visible = {run.shown, [id = run.id](bool on) { send(ShowRun{id, on}); }}
class PlotVisibility {
public:
    PlotVisibility(std::same_as<bool> auto shown) : m_shown(shown) {}
    PlotVisibility(State<bool> shown) : m_state(std::move(shown)) {}
    PlotVisibility(bool shown, std::function<void(bool)> onChange)
        : m_shown(shown), m_onChange(std::move(onChange)) {}

    bool shown() const { return m_state ? m_state->value() : m_shown; }
    bool canSwitch() const { return m_state.has_value() || m_onChange != nullptr; }
    void flip() const {
        if (m_state) {
            m_state->set(!m_state->value());
        } else if (m_onChange) {
            m_onChange(!m_shown);
        }
    }

    bool operator==(const PlotVisibility& other) const { return shown() == other.shown(); }

private:
    bool m_shown = true;
    std::optional<State<bool>> m_state;
    std::function<void(bool)> m_onChange;
};

// One line of a LinePlot.
struct PlotSeries {
    std::string label;               // in the legend; none when empty
    // By ascending x. A point that is not finite (NaN) interrupts the line.
    std::vector<PlotPoint> points;
    std::optional<Color> color;      // default: by position, from the theme
    float width = 2.f;
    // The lengths of dashes and gaps in turn, in pixels, as in StrokeStyle;
    // empty for a solid line. The legend shows the same pattern.
    std::vector<float> dash;
    // Right: against a second y axis on the right, with its own range, for
    // values of another unit. The legend marks such a series with an "R".
    PlotAxis axis = PlotAxis::Left;
    // A hidden series keeps its legend entry, dimmed, but its line is not drawn
    // and its values do not count for the y axis.
    PlotVisibility visible = true;
    // Series of one run, such as "Trial" or "Model": the legend shows the
    // group's name once, before its consecutive series.
    std::string group;

    bool operator==(const PlotSeries&) const = default;

    // Forgets the points more than `span` older (in x) than the newest one, so
    // that a series which is appended to forever does not grow forever. One
    // older point stays: the line comes from there.
    void keepLast(double span) {
        auto newest = points.rbegin();
        while (newest != points.rend() && !std::isfinite(newest->x)) ++newest;
        if (newest == points.rend()) return;
        const double from = newest->x - span;
        const auto first = std::find_if(points.begin(), points.end(),
                                        [from](const PlotPoint& p) { return p.x >= from; });
        if (first != points.begin() && first != points.end())
            points.erase(points.begin(), first - 1);
    }
};

// A fill between two series, over the x range they share, in a light tint of
// `to`'s color. For the difference between two runs. The band takes the series
// themselves, as they are given to the plot; a hidden one draws no band.
//
//   LinePlot({trialHeading, modelHeading},
//            {.bands = {{.from = modelHeading, .to = trialHeading, .label = "Difference"}}}, m)
//
// Where `from` is above `to` and where it is below can have tints of their
// own, such as a model over a trial against under it:
//
//   {.from = model, .to = trial,
//    .above = {.color = theme.danger, .label = "Model above"},
//    .below = {.color = theme.success, .label = "Model below"}}
struct PlotBandSide {
    std::optional<Color> color; // a light tint of it; default: the band's own
    std::string label;          // in the legend; none when empty

    bool set() const { return color.has_value() || !label.empty(); }
};

struct PlotBand {
    PlotSeries from;
    PlotSeries to;
    std::string label; // in the legend; none when empty
    PlotBandSide above;
    PlotBandSide below;

    bool split() const { return above.set() || below.set(); }
};

struct PlotOptions {
    // Show only the newest part of the data, this long in x: the plot fills up
    // from the left and then rolls. 0 shows everything.
    double window = 0.0;
    // Fixed ends of the y axis. Without them it follows the visible data, in
    // whole steps of the axis.
    std::optional<double> minY;
    std::optional<double> maxY;
    // What the axes show, with the unit, such as "Time (s)" and "Angle (°)".
    // The x title is centered under the x labels; the y title stands above the
    // y labels, so no text is turned. Empty: none.
    std::string xTitle;
    std::string yTitle;
    // Lines and points over the series. One outside the ranges shown is left
    // out.
    std::vector<PlotMarker> markers;
    PlotMarkerLabels markerLabels = PlotMarkerLabels::Inside;
    // The right y axis, when a series uses it: fixed ends and a title, as for
    // the left one. The grid follows the left axis.
    std::optional<double> minY2;
    std::optional<double> maxY2;
    std::string y2Title;
    // Fills between pairs of series, under the lines.
    std::vector<PlotBand> bands;
};

namespace detail {

struct PlotRange {
    double lo = 0.0, hi = 1.0;
    double span() const { return hi - lo; }
};

// Leaves out NaN and infinity, and what would overflow on the way to pixels.
inline bool plottable(double v) { return std::abs(v) < 1e100; }
inline bool plottable(const PlotPoint& p) { return plottable(p.x) && plottable(p.y); }

// Makes room around a range without a (meaningful) length; a fixed end stays.
inline PlotRange widened(PlotRange r, bool fixedLo = false, bool fixedHi = false) {
    const double size = std::max(std::abs(r.lo), std::abs(r.hi));
    if (r.span() > std::max(1e-9 * size, 1e-90)) return r;
    const double pad = size > 1e-80 ? size * 0.1 : 1.0;
    if (fixedLo) return {r.lo, r.lo + pad};
    if (fixedHi) return {r.hi - pad, r.hi};
    const double mid = r.lo + r.span() / 2.0;
    return {mid - pad, mid + pad};
}

// The smallest of 1, 2, 5, 10, 20, 50, ... (and 0.5, 0.2, ...) from `least` on.
inline double niceStep(double least) {
    const double base = std::pow(10.0, std::floor(std::log10(least)));
    for (double m : {1.0, 2.0, 5.0})
        if (m * base >= least * (1.0 - 1e-9)) return m * base;
    return 10.0 * base;
}

// The next of 1, 2, 5, 10, ... below `step`.
inline double smallerNiceStep(double step) {
    const double base = std::pow(10.0, std::floor(std::log10(step) + 1e-9));
    const double m = step / base;
    return m > 4.5 ? 2.0 * base : m > 1.5 ? base : 0.5 * base;
}

// The x axis: all the data, or the window at its end. A point without a y
// counts, so that the time goes on while a sensor has nothing to report.
inline PlotRange plotRangeX(const std::vector<PlotSeries>& series, double window) {
    PlotRange r;
    bool any = false;
    for (const PlotSeries& s : series)
        for (const PlotPoint& p : s.points) {
            if (!plottable(p.x)) continue;
            r = any ? PlotRange{std::min(r.lo, p.x), std::max(r.hi, p.x)} : PlotRange{p.x, p.x};
            any = true;
        }
    if (window > 0.0 && plottable(window)) {
        if (!any || r.span() < window) r.hi = r.lo + window;
        else r.lo = r.hi - window;
    }
    return r.hi > r.lo ? r : widened(r);
}

// The unbroken pieces of a line from x = lo on. A piece that begins before it
// starts exactly there.
inline std::vector<std::vector<PlotPoint>> plotPieces(const std::vector<PlotPoint>& points,
                                                      double lo) {
    std::vector<std::vector<PlotPoint>> pieces;
    const PlotPoint* before = nullptr;   // the last point, when left of lo
    bool open = false;
    for (const PlotPoint& p : points) {
        if (!plottable(p) || p.x < lo) {
            before = plottable(p) ? &p : nullptr;
            open = false;
            continue;
        }
        if (!open) {
            pieces.emplace_back();
            if (before && p.x > lo) {
                const double t = (lo - before->x) / (p.x - before->x);
                pieces.back().push_back({lo, before->y + t * (p.y - before->y)});
            }
            before = nullptr;
            open = true;
        }
        pieces.back().push_back(p);
    }
    return pieces;
}

// Reduces points that share half a DIP in x to the first, lowest, highest and
// last of them. It looks the same, and a line costs no more than the plot is
// wide, however many points it has.
inline std::vector<Point> thinnedOut(const std::vector<Point>& pts) {
    std::vector<Point> out;
    for (std::size_t i = 0, end; i < pts.size(); i = end) {
        const float column = std::floor(pts[i].x * 2.f);
        std::size_t low = i, high = i;
        for (end = i + 1; end < pts.size() && std::floor(pts[end].x * 2.f) == column; ++end) {
            if (pts[end].y < pts[low].y) low = end;
            if (pts[end].y > pts[high].y) high = end;
        }
        std::size_t last = pts.size();   // none yet
        for (std::size_t k : {i, std::min(low, high), std::max(low, high), end - 1}) {
            if (k != last) out.push_back(pts[k]);
            last = k;
        }
    }
    return out;
}

struct PlotTick {
    double value = 0.0;
    std::string label;
};

// The multiples of `step` in the range, with as many decimals as the step has.
inline std::vector<PlotTick> plotTicks(const PlotRange& r, double step) {
    std::vector<PlotTick> ticks;
    const int decimals =
        std::max(0, -static_cast<int>(std::floor(std::log10(step) + 1e-9)));
    const bool plain = decimals <= 9 && std::max(std::abs(r.lo), std::abs(r.hi)) < 1e15;
    const double first = std::ceil(r.lo / step - 1e-9);
    const double last = std::floor(r.hi / step + 1e-9);
    for (int i = 0; i < 200 && first + i <= last; ++i) {
        const double n = first + i;
        const double v = n == 0.0 ? 0.0 : n * step;   // no "-0"
        char text[40];
        std::snprintf(text, sizeof text, plain ? "%.*f" : "%.*g", plain ? decimals : 6, v);
        ticks.push_back({v, text});
    }
    return ticks;
}

// The widest label, if all digits were zeros: the plot must not twitch when
// the digits change.
inline int widestLabel(DrawScope& d, const std::vector<PlotTick>& ticks, const Font& font) {
    int w = 0;
    for (const PlotTick& t : ticks) {
        std::string s = t.label;
        for (char& c : s)
            if (c >= '0' && c <= '9') c = '0';
        w = std::max(w, d.measureText(s, font).w);
    }
    return w;
}

// Colors that stay apart from their neighbors, also for the color-blind, on a
// light and on a dark surface. They are not repeated: what comes after them is
// gray, and needs a color of its own.
inline Color plotColor(const PlotSeries& s, std::size_t index, const Theme& t) {
    static constexpr Color kLight[] = {
        Color::fromHex(0xFFF47230), Color::fromHex(0xFF00B894), Color::fromHex(0xFFF2A600),
        Color::fromHex(0xFFEE7FAC), Color::fromHex(0xFF008A17)};
    static constexpr Color kDark[] = {
        Color::fromHex(0xFFE76624), Color::fromHex(0xFF00A888), Color::fromHex(0xFFD28E05),
        Color::fromHex(0xFFE24D8B), Color::fromHex(0xFF0AAC23)};
    if (s.color) return *s.color;
    if (index == 0) return t.primary;
    if (index > std::size(kLight)) return t.textSecondary;
    const bool dark = t.surface.r * 3 + t.surface.g * 6 + t.surface.b < 1280;
    return (dark ? kDark : kLight)[index - 1];
}

// Where each legend entry is, for clicks on it.
struct PlotLegendEntry {
    std::size_t series = 0;
    Rect rect;
};
using PlotLegend = std::vector<PlotLegendEntry>;

// The pattern of a dashed series, scaled so that its legend mark shows two
// dashes with the gap between them.
inline std::vector<float> legendDash(std::vector<float> dash, int mark) {
    if (dash.size() < 2 || 2.f * dash[0] + dash[1] <= 0.f) return dash;
    const float scale = static_cast<float>(mark) / (2.f * dash[0] + dash[1]);
    for (float& f : dash) f *= scale;
    return dash;
}

inline constexpr std::uint8_t kBandAlpha = 60;

// Where a band's series is among the plot's, if it is there: for its color
// when it has none of its own.
inline std::optional<std::size_t> seriesIndex(const std::vector<PlotSeries>& series,
                                              const PlotSeries& s) {
    for (std::size_t i = 0; i < series.size(); ++i)
        if (series[i] == s) return i;
    return std::nullopt;
}

// The color of a band: a tint of its `to` series' color.
inline Color bandColor(const std::vector<PlotSeries>& series, const PlotBand& b, const Theme& t) {
    const auto i = seriesIndex(series, b.to);
    return plotColor(b.to, i.value_or(0), t).withAlpha(kBandAlpha);
}

// The tint of one side of a split band.
inline Color bandSideColor(const std::vector<PlotSeries>& series,
                           const PlotBand& b,
                           const PlotBandSide& side,
                           const Theme& t) {
    if (!side.color) return bandColor(series, b, t);
    return side.color->a == 255 ? side.color->withAlpha(kBandAlpha) : *side.color;
}

// A band's legend entries: its label, or the label of each side when split.
inline std::vector<std::pair<std::string, Color>> bandLegend(const std::vector<PlotSeries>& series,
                                                             const PlotBand& b,
                                                             const Theme& t) {
    if (!b.from.visible.shown() || !b.to.visible.shown()) return {};
    std::vector<std::pair<std::string, Color>> entries;
    if (!b.split()) {
        if (!b.label.empty()) entries.push_back({b.label, bandColor(series, b, t)});
        return entries;
    }
    for (const PlotBandSide* side : {&b.above, &b.below})
        if (!side->label.empty())
            entries.push_back({side->label, bandSideColor(series, b, *side, t)});
    return entries;
}

// A run of a band on screen: x, and the y of `from` and of `to`. Cut where
// they cross into pieces that lie each on one side; true for `from` above.
inline std::vector<std::pair<bool, std::vector<std::array<float, 3>>>> bandSides(
    const std::vector<std::array<float, 3>>& run) {
    std::vector<std::pair<bool, std::vector<std::array<float, 3>>>> pieces;
    const auto aboveAt = [](const std::array<float, 3>& p) { return p[1] < p[2]; };
    for (std::size_t i = 0; i < run.size(); ++i) {
        const bool above = aboveAt(run[i]);
        if (pieces.empty()) {
            pieces.push_back({above, {run[i]}});
            continue;
        }
        const auto& prev = run[i - 1];
        if (above != pieces.back().first && run[i][1] != run[i][2]) {
            // where the two lines meet, between the points
            const float d0 = prev[1] - prev[2], d1 = run[i][1] - run[i][2];
            const float f = d0 == d1 ? 0.f : d0 / (d0 - d1);
            const float x = prev[0] + (run[i][0] - prev[0]) * f;
            const float y = prev[1] + (run[i][1] - prev[1]) * f;
            pieces.back().second.push_back({x, y, y});
            pieces.push_back({above, {{x, y, y}}});
        }
        pieces.back().second.push_back(run[i]);
    }
    return pieces;
}

// The y of a piece (by ascending x) at x, between its points.
inline double pieceAt(const std::vector<PlotPoint>& piece, double x) {
    const auto it = std::ranges::lower_bound(piece, x, {}, &PlotPoint::x);
    if (it == piece.begin()) return piece.front().y;
    if (it == piece.end()) return piece.back().y;
    const PlotPoint& b = *it;
    const PlotPoint& a = *(it - 1);
    return b.x == a.x ? b.y : a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
}

// The outlines of the band between two series' pieces: along `a` from left to
// right, then back along `b`, wherever both have points.
inline std::vector<std::vector<std::pair<double, std::pair<double, double>>>> bandRuns(
    const std::vector<std::vector<PlotPoint>>& a,
    const std::vector<std::vector<PlotPoint>>& b) {
    std::vector<std::vector<std::pair<double, std::pair<double, double>>>> runs;
    for (const auto& pa : a)
        for (const auto& pb : b) {
            if (pa.size() < 2 || pb.size() < 2) continue;
            const double lo = std::max(pa.front().x, pb.front().x);
            const double hi = std::min(pa.back().x, pb.back().x);
            if (!(lo < hi)) continue;
            std::vector<double> xs{lo, hi};
            for (const PlotPoint& p : pa)
                if (p.x > lo && p.x < hi) xs.push_back(p.x);
            for (const PlotPoint& p : pb)
                if (p.x > lo && p.x < hi) xs.push_back(p.x);
            std::ranges::sort(xs);
            const auto [first, last] = std::ranges::unique(xs);
            xs.erase(first, last);
            auto& run = runs.emplace_back();
            for (double x : xs) run.push_back({x, {pieceAt(pa, x), pieceAt(pb, x)}});
        }
    return runs;
}

// A point marker's shape at p, on a backing in the window color so that it
// stays visible over the lines. All shapes are about as big as the circle.
inline void drawMarkerShape(DrawScope& d, MarkerShape shape, Point p, Color color, Color backing) {
    const auto polygon = [&](std::initializer_list<Point> unit, float size) {
        std::vector<Point> pts;
        for (const Point& u : unit) pts.push_back({p.x + u.x * size, p.y + u.y * size});
        return pts;
    };
    switch (shape) {
    case MarkerShape::Circle:
        d.drawPoints({p}, backing, 6.f);
        d.drawPoints({p}, color, 4.f);
        return;
    case MarkerShape::Cross: {
        const auto cross = [&](float half, float width, Color c) {
            const StrokeStyle style{.width = width, .cap = StrokeCap::Round};
            d.drawPolyline({{p.x - half, p.y - half}, {p.x + half, p.y + half}}, c, style);
            d.drawPolyline({{p.x - half, p.y + half}, {p.x + half, p.y - half}}, c, style);
        };
        cross(4.5f, 5.f, backing);
        cross(4.5f, 2.f, color);
        return;
    }
    case MarkerShape::Square: {
        const std::initializer_list<Point> unit{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        d.fillPolygon(polygon(unit, 5.5f), backing);
        d.fillPolygon(polygon(unit, 3.6f), color);
        return;
    }
    case MarkerShape::Diamond: {
        const std::initializer_list<Point> unit{{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        d.fillPolygon(polygon(unit, 7.5f), backing);
        d.fillPolygon(polygon(unit, 5.f), color);
        return;
    }
    case MarkerShape::Triangle: { // pointing up, centered on p
        const std::initializer_list<Point> unit{{0, -1}, {0.866f, 0.5f}, {-0.866f, 0.5f}};
        d.fillPolygon(polygon(unit, 8.5f), backing);
        d.fillPolygon(polygon(unit, 5.5f), color);
        return;
    }
    }
}

// Draws the legend from the top left corner on; returns its height. A hidden
// series is dimmed; `hovered` (an index into series) gets a veil.
inline int drawPlotLegend(DrawScope& d,
                          const std::vector<PlotSeries>& series,
                          const Theme& t,
                          int lineHeight,
                          PlotLegend* legend = nullptr,
                          int hovered = -1,
                          const std::vector<PlotBand>& bands = {}) {
    constexpr int kMark = 14, kGap = 6, kBetween = 16;
    int x = 0, y = 0;
    bool any = false;
    if (legend) legend->clear();
    const Font heading{t.captionFont.family, t.captionFont.size, FontWeight::Bold};
    std::string group; // the one whose heading was drawn last
    for (std::size_t i = 0; i < series.size(); ++i) {
        if (series[i].label.empty()) continue;
        if (series[i].group != group) {
            group = series[i].group;
            if (!group.empty()) { // the group's name, on the line of its first entry
                const std::string text = group + ":";
                const int w = d.measureText(text, heading).w;
                if (x > 0) x += kBetween / 2;
                if (x > 0 && x + w > d.width()) {
                    x = 0;
                    y += lineHeight;
                }
                d.drawText(text, heading, t.text, x, y);
                x += w + kGap + 2;
            }
        }
        const bool right = series[i].axis == PlotAxis::Right;
        const int textW = d.measureText(series[i].label, t.captionFont).w;
        const int w = kMark + kGap + textW + (right ? kGap + d.measureText("R", t.captionFont).w : 0);
        if (x > 0 && x + w > d.width()) {
            x = 0;
            y += lineHeight;
        }
        const Rect entry{x - kBetween / 4, y, w + kBetween / 2, lineHeight};
        if (legend) legend->push_back({i, entry});
        if (static_cast<int>(i) == hovered)
            d.fillRoundedRect(entry, 4.f, t.text.withAlpha(20));
        const bool shown = series[i].visible.shown();
        const Color mark = shown ? plotColor(series[i], i, t) : t.border;
        const float midY = static_cast<float>(y) + static_cast<float>(lineHeight) / 2.f;
        if (series[i].dash.empty()) d.fillRect({x, midY - 1.5f, kMark, 3}, mark);
        else
            d.drawPolyline({{static_cast<float>(x), midY}, {static_cast<float>(x + kMark), midY}},
                           mark, {.width = 3.f, .dash = legendDash(series[i].dash, kMark)});
        const Color text = shown ? t.textSecondary : t.textSecondary.withAlpha(110);
        d.drawText(series[i].label, t.captionFont, text, x + kMark + kGap, y);
        if (right) d.drawText("R", t.captionFont, text, x + kMark + kGap + textW + kGap, y);
        x += w + kBetween;
        any = true;
    }
    for (const PlotBand& b : bands)
        for (const auto& [text, c] : bandLegend(series, b, t)) {
            const int w = kMark + kGap + d.measureText(text, t.captionFont).w;
            if (x > 0) x += kBetween / 2;
            if (x > 0 && x + w > d.width()) {
                x = 0;
                y += lineHeight;
            }
            d.fillRect(Rect{x, y + 2, kMark, std::max(2, lineHeight - 4)}, c);
            d.drawText(text, t.captionFont, t.textSecondary, x + kMark + kGap, y);
            x += w + kBetween;
            any = true;
        }
    return any ? y + lineHeight + 6 : 0;
}

inline void drawLinePlot(DrawScope& d, const std::vector<PlotSeries>& series,
                         const PlotOptions& options, PlotLegend* legend = nullptr,
                         int hovered = -1) {
    const Theme t = currentTheme();
    const Font& font = t.captionFont;
    const int lineHeight = d.measureText("0", font).h;
    constexpr int kGapX = 6, kGapY = 4;   // between the plot and its labels

    int top = drawPlotLegend(d, series, t, lineHeight, legend, hovered, options.bands);
    const bool twoAxes = std::ranges::any_of(
        series, [](const PlotSeries& s) { return s.axis == PlotAxis::Right; });
    const std::string& y2Title = twoAxes ? options.y2Title : std::string{};
    if (!options.yTitle.empty() || !y2Title.empty()) {
        if (!options.yTitle.empty()) d.drawText(options.yTitle, font, t.textSecondary, 0, top);
        if (!y2Title.empty())
            d.drawText(y2Title, font, t.textSecondary,
                       d.width() - d.measureText(y2Title, font).w, top);
        top += lineHeight + kGapY;
    }
    // The strip for the markers' labels, kept even while none shows, so that
    // the plot does not jump as markers come and go.
    const bool labelsAbove = options.markerLabels == PlotMarkerLabels::Above;
    const int strip = top;
    if (labelsAbove) top += lineHeight + kGapY;
    // Half a line of space for the topmost label, which is centered on its tick.
    top += lineHeight / 2 + 1;
    const int below = options.xTitle.empty() ? 0 : kGapY + lineHeight;   // the x title
    const int height = d.height() - top - kGapY - lineHeight - below;
    if (height < lineHeight) return;

    const PlotRange rx = plotRangeX(series, options.window);
    std::vector<std::vector<std::vector<PlotPoint>>> lines;
    for (const PlotSeries& s : series)
        lines.push_back(s.visible.shown() ? plotPieces(s.points, rx.lo)
                                  : std::vector<std::vector<PlotPoint>>{});

    // ---- y axes: the visible values, out to whole steps where not fixed
    struct YAxis {
        PlotRange range;
        std::vector<PlotTick> ticks;
    };
    const auto yAxis = [&](PlotAxis which, const std::optional<double>& minY,
                           const std::optional<double>& maxY) {
        PlotRange ry;
        bool any = false;
        for (std::size_t i = 0; i < series.size(); ++i) {
            if (series[i].axis != which) continue;
            for (const auto& piece : lines[i])
                for (const PlotPoint& p : piece) {
                    ry = any ? PlotRange{std::min(ry.lo, p.y), std::max(ry.hi, p.y)}
                             : PlotRange{p.y, p.y};
                    any = true;
                }
        }
        const bool fixedLo = minY && plottable(*minY);
        const bool fixedHi = maxY && plottable(*maxY);
        if (fixedLo) ry.lo = *minY;
        if (fixedHi) ry.hi = *maxY;
        ry = widened(ry, fixedLo, fixedHi);
        double step = niceStep(ry.span() / std::max(1, height * 4 / (lineHeight * 7)));
        if (!fixedLo) ry.lo = std::floor(ry.lo / step + 1e-9) * step;
        if (!fixedHi) ry.hi = std::ceil(ry.hi / step - 1e-9) * step;
        std::vector<PlotTick> ticks = plotTicks(ry, step);
        // Fixed ends may hold a single step of that size or less, such as 0 in
        // -40..40 with a step of 100: smaller steps, until there are two labels.
        for (int i = 0; i < 6 && ticks.size() < 2; ++i) {
            step = smallerNiceStep(step);
            ticks = plotTicks(ry, step);
        }
        return YAxis{ry, std::move(ticks)};
    };
    const YAxis leftAxis = yAxis(PlotAxis::Left, options.minY, options.maxY);
    const PlotRange& ry = leftAxis.range;
    const std::vector<PlotTick>& ticksY = leftAxis.ticks;
    const std::optional<YAxis> rightAxis =
        twoAxes ? std::optional(yAxis(PlotAxis::Right, options.minY2, options.maxY2))
                : std::nullopt;
    const int left = widestLabel(d, ticksY, font) + kGapX;
    const int rightLabels = rightAxis ? widestLabel(d, rightAxis->ticks, font) + kGapX : 0;

    // ---- x axis: as many labels as there is room for
    double stepX = niceStep(rx.span() / std::max(1, (d.width() - left - rightLabels) / 40));
    std::vector<PlotTick> ticksX;
    int width = 0;
    while (true) {
        ticksX = plotTicks(rx, stepX);
        const int label = widestLabel(d, ticksX, font);
        // The last one may stick out, unless the right labels are there.
        width = d.width() - left - std::max(label / 2, rightLabels) - 1;
        if (width <= 0) return;
        if (ticksX.size() < 2 || stepX / rx.span() * width >= label + 16) break;
        stepX = niceStep(stepX * 1.5);
    }

    const auto toX = [&](double x) {
        return static_cast<float>(left + (x - rx.lo) / rx.span() * width);
    };
    // Values far outside of a fixed range stay within what a GPU can draw.
    const auto toYIn = [&](const PlotRange& r, double y) {
        return static_cast<float>(
            std::clamp(top + (r.hi - y) / r.span() * height, -1e4, 1e4));
    };
    const auto toY = [&](double y) { return toYIn(ry, y); };

    // ---- grid and labels; the zero line stands out a little
    for (const PlotTick& tick : ticksY) {
        const float y = toY(tick.value);
        d.fillRect({left, std::round(y - 0.5f), width, 1},
                   tick.value == 0.0 ? t.trackOff : t.border);
        const Size s = d.measureText(tick.label, font);
        d.drawText(tick.label, font, t.textSecondary, left - kGapX - s.w,
                   std::round(y - static_cast<float>(s.h) / 2.f));
    }
    if (rightAxis)
        for (const PlotTick& tick : rightAxis->ticks) {
            const float y = toYIn(rightAxis->range, tick.value);
            const Size s = d.measureText(tick.label, font);
            d.drawText(tick.label, font, t.textSecondary, left + width + kGapX,
                       std::round(y - static_cast<float>(s.h) / 2.f));
        }
    for (const PlotTick& tick : ticksX) {
        const float x = toX(tick.value);
        d.fillRect({std::round(x - 0.5f), top, 1, height}, t.border);
        const Size s = d.measureText(tick.label, font);
        d.drawText(tick.label, font, t.textSecondary,
                   std::round(x - static_cast<float>(s.w) / 2.f), top + height + kGapY);
    }
    d.fillRect({left, top + height - 1, width, 1}, t.trackOff);
    if (!options.xTitle.empty()) {
        const Size s = d.measureText(options.xTitle, font);
        const int x = std::clamp(left + (width - s.w) / 2, 0, std::max(0, d.width() - s.w));
        d.drawText(options.xTitle, font, t.textSecondary, x,
                   top + height + kGapY + lineHeight + kGapY);
    }

    // ---- the lines; a little room for the width of one along the edge
    d.pushClip({left, top - 2, width + 2, height + 4});
    // A band's series: its pieces as drawn, and the range its y is read in.
    const auto bandSide = [&](const PlotSeries& s) {
        const PlotRange& range = s.axis == PlotAxis::Right && rightAxis ? rightAxis->range : ry;
        if (const auto i = seriesIndex(series, s)) return std::pair{lines[*i], range};
        return std::pair{s.visible.shown() ? plotPieces(s.points, rx.lo)
                                   : std::vector<std::vector<PlotPoint>>{},
                         range};
    };
    for (const PlotBand& b : options.bands) { // under the lines
        const auto [from, fromRange] = bandSide(b.from);
        const auto [to, toRange] = bandSide(b.to);
        const Color aboveColor = bandSideColor(series, b, b.above, t);
        const Color belowColor = bandSideColor(series, b, b.below, t);
        for (const auto& run : bandRuns(from, to)) {
            std::vector<std::array<float, 3>> onScreen;
            onScreen.reserve(run.size());
            for (const auto& [x, ys] : run)
                onScreen.push_back({toX(x), toYIn(fromRange, ys.first), toYIn(toRange, ys.second)});
            const auto fill = [&](const std::vector<std::array<float, 3>>& piece, Color c) {
                std::vector<Point> outline;
                outline.reserve(piece.size() * 2);
                for (const auto& p : piece) outline.push_back({p[0], p[1]});
                for (auto it = piece.rbegin(); it != piece.rend(); ++it)
                    outline.push_back({(*it)[0], (*it)[2]});
                d.fillPolygon(outline, c);
            };
            // In pieces, also in one color: an outline may not cross itself.
            for (const auto& [above, piece] : bandSides(onScreen)) {
                fill(piece, above ? aboveColor : belowColor);
            }
        }
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Color color = plotColor(series[i], i, t);
        const PlotRange& range =
            series[i].axis == PlotAxis::Right && rightAxis ? rightAxis->range : ry;
        std::vector<Point> alone;   // no neighbor to draw a line to
        for (const auto& piece : lines[i]) {
            std::vector<Point> pts;
            pts.reserve(piece.size());
            for (const PlotPoint& p : piece) pts.push_back({toX(p.x), toYIn(range, p.y)});
            if (pts.size() == 1) alone.push_back(pts[0]);
            else d.drawPolyline(thinnedOut(pts), color,
                                // Pointed corners would look like higher peaks.
                                {.width = series[i].width,
                                 .dash = series[i].dash,
                                 .join = StrokeJoin::Round});
        }
        if (!alone.empty()) d.drawPoints(alone, color, std::max(2.f, series[i].width));
    }
    d.popClip();

    // ---- the markers, over the lines
    const auto label = [&](const std::string& text, Color color, int x, int y) {
        if (text.empty()) return;
        const Size s = d.measureText(text, font);
        x = std::clamp(x, left, std::max(left, left + width - s.w));
        // On a backing in the window color, so that the lines do not cross it.
        d.fillRoundedRect(Rect{x - 2, y, s.w + 4, s.h}, 3.f, t.background.withAlpha(230));
        d.drawText(text, font, color, x, y);
    };
    struct Above {
        int x;   // the line's
        const PlotMarker* marker;
    };
    std::vector<Above> above;
    for (const PlotMarker& m : options.markers) {
        if (!m.visible) continue;
        const Color color = m.color.value_or(t.text);
        const PlotRange& yr = m.axis == PlotAxis::Right && rightAxis ? rightAxis->range : ry;
        const bool hasX = m.x && plottable(*m.x), hasY = m.y && plottable(*m.y);
        if ((m.x && (!hasX || *m.x < rx.lo || *m.x > rx.hi)) ||
            (m.y && (!hasY || *m.y < yr.lo || *m.y > yr.hi)) || (!hasX && !hasY))
            continue;
        if (hasX && hasY) {   // a point, its label above and right of it
            const Point p{toX(*m.x), toYIn(yr, *m.y)};
            drawMarkerShape(d, m.shape, p, color, t.background);
            label(m.label, color, static_cast<int>(p.x) + 6,
                  static_cast<int>(p.y) - lineHeight - 2);
        } else if (hasX) {    // a vertical line, its label at the top
            const float x = std::round(toX(*m.x) - 0.5f);
            d.fillRect(RectF{x, static_cast<float>(top), 1.f, static_cast<float>(height)}, color);
            if (labelsAbove) {
                if (!m.label.empty()) above.push_back({static_cast<int>(x), &m});
                continue;
            }
            const int w = d.measureText(m.label, font).w;
            label(m.label, color,
                  static_cast<int>(x) + 3 + w <= left + width ? static_cast<int>(x) + 3
                                                               : static_cast<int>(x) - 2 - w,
                  top);
        } else {              // a horizontal line, its label at the right end
            const float y = std::round(toYIn(yr, *m.y) - 0.5f);
            d.fillRect(RectF{static_cast<float>(left), y, static_cast<float>(width), 1.f}, color);
            const int w = d.measureText(m.label, font).w;
            label(m.label, color, left + width - w - 4, static_cast<int>(y) - lineHeight - 1);
        }
    }
    // ---- the labels in the strip: centered on their lines, from left to right,
    // each moved right of the one before it; one that no longer fits is left out
    std::ranges::stable_sort(above, {}, &Above::x);
    constexpr int kApart = 4;
    int free = left;
    for (const Above& a : above) {
        const int w = d.measureText(a.marker->label, font).w;
        const int x = std::max(std::clamp(a.x - w / 2, left, std::max(left, left + width - w)), free);
        if (x + w > left + width) continue;
        d.drawText(a.marker->label, font, a.marker->color.value_or(t.text), x, strip);
        free = x + w + kApart;
    }
}

inline std::function<void(DrawScope&)> linePlotDrawing(std::vector<PlotSeries> series,
                                                       PlotOptions options) {
    // Shared, as the engine copies the function.
    return [series = std::make_shared<const std::vector<PlotSeries>>(std::move(series)),
            options](DrawScope& d) { drawLinePlot(d, *series, options); };
}

// A plot whose legend entries switch series on and off: a section of its own,
// so that the hover veil repaints only the plot.
inline Element togglePlot(std::vector<PlotSeries> series, Modifier m, PlotOptions options) {
    auto data = std::make_shared<const std::vector<PlotSeries>>(std::move(series));
    return Section([data, m, options]() -> Element {
        State<int> hovered = watch(-1);
        auto legend = std::make_shared<PlotLegend>();
        const auto at = [data, legend](const PointerEvent& e) -> int {
            for (const PlotLegendEntry& entry : *legend) {
                if ((*data)[entry.series].visible.canSwitch() &&
                    entry.rect.contains(static_cast<int>(std::floor(e.x)),
                                        static_cast<int>(std::floor(e.y)))) {
                    return static_cast<int>(entry.series);
                }
            }
            return -1;
        };
        Modifier mod = m;
        mod.pointerInput([data, hovered, at](const PointerEvent& e) -> bool {
            const int i = e.type == PointerEventType::Leave ? -1 : at(e);
            if (hovered.value() != i) hovered = i;
            if (e.type == PointerEventType::Press) return i >= 0;   // else declined
            if (e.type == PointerEventType::Click && i >= 0) {
                (*data)[static_cast<std::size_t>(i)].visible.flip();
            }
            return true;
        });
        return DrawArea(std::move(mod), [data, options, legend, hovered](DrawScope& d) {
            drawLinePlot(d, *data, options, legend.get(), hovered.value());
        });
    });
}

} // namespace detail

// Lines over a common x axis, with labeled axes, a grid, and a legend for the
// series that have a label. Read the data from a State or CrossThreadState in the
// section, and the plot follows it:
//
//   static Element Speed(CrossThreadState<PlotSeries> speed) {
//       return LinePlot({speed.copy()},
//                       {.window = 60,   // the last minute
//                        .xTitle = "Time (s)", .yTitle = "Speed (kn)"},
//                       Modifier{}.fillMaxWidth().height(160));
//   }
//   // on any thread:
//   speed.update([&](PlotSeries& s) {
//       s.points.push_back({seconds, knots});
//       s.keepLast(60);
//   });
//
// Like a DrawArea it has no size of its own. Series of another unit can go
// on a second y axis on the right: PlotSeries::axis = PlotAxis::Right.
//
// A series whose visibility is a State is switched on and off by a click on its
// legend entry:
//
//   const auto showRudder = watch(true);
//   LinePlot({{.label = "Rudder", .points = rudder, .visible = showRudder},
//             {.label = "Heading", .points = heading}})
inline Element LinePlot(std::vector<PlotSeries> series, PlotOptions options = {},
                        Modifier m = {}) {
    const auto canSwitch = [](const PlotSeries& one) { return one.visible.canSwitch(); };
    if (std::ranges::any_of(series, canSwitch))
        return detail::togglePlot(std::move(series), std::move(m), std::move(options));
    return DrawArea(std::move(m), detail::linePlotDrawing(std::move(series), options));
}
template <std::same_as<Modifier> M>
inline Element LinePlot(std::vector<PlotSeries> series, M m) {
    return LinePlot(std::move(series), PlotOptions{}, std::move(m));
}

// Classic API.
inline void LinePlot(ComposeScope& s, std::vector<PlotSeries> series, const Modifier& m = {},
                     PlotOptions options = {}) {
    DrawArea(s, m, detail::linePlotDrawing(std::move(series), options));
}

} // namespace v1
} // namespace miune
