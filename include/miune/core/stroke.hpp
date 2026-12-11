// Miune — how lines are drawn: width, dashes, corners and ends.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "miune/core/geometry.hpp"

namespace miune { inline namespace v1 {

// The corners of a line. A miter longer than kMiterLimit line widths is cut off
// like a bevel, so a sharp corner does not turn into a spike.
enum class StrokeJoin { Miter, Round, Bevel };
// Both ends of a line, and of every dash. Square and Round reach half a line
// width further than Butt.
enum class StrokeCap { Butt, Round, Square };

inline constexpr float kMiterLimit = 4.f;

// Name what differs from a thin solid line, in this order:
//   d.drawPolyline(track, c, {.width = 2, .dash = {8, 4}, .cap = StrokeCap::Round});
struct StrokeStyle {
    float width = 1.f;
    // The lengths of dashes and gaps in turn, in the same units as the points;
    // empty for a solid line. {0, 6} with round caps is a dotted line.
    std::vector<float> dash{};
    StrokeJoin join = StrokeJoin::Miter;
    StrokeCap cap = StrokeCap::Butt;
    float dashOffset = 0.f;   // how far into the pattern the line starts
};

// ---- for backends ---------------------------------------------------------
namespace detail {

// The part of a→b inside of r, as distances from a (b is `length` away). False
// when there is none.
inline bool clipSegment(Point a, Point b, double length, const RectF& r, double& from,
                        double& to) {
    double t0 = 0.0, t1 = 1.0;
    const auto axis = [&](double p, double d, double lo, double hi) {
        if (d == 0.0) return p >= lo && p <= hi;
        double n = (lo - p) / d, f = (hi - p) / d;
        if (n > f) std::swap(n, f);
        t0 = std::max(t0, n);
        t1 = std::min(t1, f);
        return t0 <= t1;
    };
    if (!axis(a.x, static_cast<double>(b.x) - a.x, r.x, r.right()) ||
        !axis(a.y, static_cast<double>(b.y) - a.y, r.y, r.bottom()))
        return false;
    from = t0 * length;
    to = t1 * length;
    return true;
}

// Takes a line apart into the runs that are drawn: itself when it is solid,
// else one per dash. emit(run, closed) gets two points or more, none twice in a
// row, or a single one for a dot that has no direction.
//
// pixel:   the size of one in the units of the points. Detail much finer than
//          that is left out.
// visible: dashes outside of it are left out. Make it larger than the clip by
//          what corners and ends reach.
template <typename Emit>
void strokeRuns(const std::vector<Point>& pts, bool closed, const StrokeStyle& style,
                float pixel, const RectF& visible, Emit&& emit) {
    const auto apart = [tiny = 0.1f * pixel](Point a, Point b) {
        return std::hypot(b.x - a.x, b.y - a.y) > tiny;
    };
    std::vector<Point> path;
    path.reserve(pts.size());
    const Point* skipped = nullptr;
    for (const Point& p : pts) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) continue;
        skipped = !path.empty() && !apart(path.back(), p) ? &p : nullptr;
        if (!skipped) path.push_back(p);
    }
    if (skipped && path.size() > 1) path.back() = *skipped;   // it ends where it ends
    while (closed && path.size() > 1 && !apart(path.back(), path.front())) path.pop_back();
    closed = closed && path.size() > 2;
    if (path.empty()) return;

    std::vector<double> pattern(style.dash.begin(), style.dash.end());
    if (pattern.size() % 2 != 0) pattern.insert(pattern.end(), style.dash.begin(), style.dash.end());
    double period = 0.0;
    for (const double d : pattern) period = d >= 0.0 ? period + d : NAN;
    if (!(period > 0.5 * pixel) || !std::isfinite(period) || path.size() < 2) {
        emit(std::as_const(path), closed);
        return;
    }

    // Where in the pattern the line is: `left` of pattern[index] to go.
    std::size_t index = 0;
    double left = 0.0;
    const auto seek = [&](double at) {
        at = std::fmod(at, period);
        if (at < 0.0) at += period;
        for (index = 0; index + 1 < pattern.size() && at > 0.0 && at >= pattern[index]; ++index)
            at -= pattern[index];
        left = std::max(0.0, pattern[index] - at);
    };
    const auto on = [&] { return index % 2 == 0; };

    std::vector<Point> run;
    // A ring's first dash may go on from its last: held back until the end.
    std::vector<Point> first;
    bool fromStart = closed, whole = true;
    const auto finish = [&] {
        whole = false;
        if (fromStart) first = run;
        else if (run.size() > 1) emit(std::as_const(run), false);
        fromStart = false;
        run.clear();
    };

    double walked = std::isfinite(style.dashOffset) ? style.dashOffset : 0.0;
    seek(walked);
    if (on()) run = {path.front()};
    else fromStart = false;
    const std::size_t segments = closed ? path.size() : path.size() - 1;
    for (std::size_t s = 0; s < segments; ++s) {
        const Point a = path[s], b = path[(s + 1) % path.size()];
        const double dx = static_cast<double>(b.x) - a.x, dy = static_cast<double>(b.y) - a.y;
        const double length = std::hypot(dx, dy);
        const auto at = [&](double t) {
            return Point{static_cast<float>(a.x + dx * t / length),
                         static_cast<float>(a.y + dy * t / length)};
        };
        // Nothing of the rest of this segment is visible.
        const auto skip = [&] {
            finish();
            seek(walked + length);
            if (on()) run = {b};
        };
        double from = 0.0, to = 0.0;
        if (!clipSegment(a, b, length, visible, from, to)) {
            skip();
            walked += length;
            continue;
        }
        double t = 0.0;
        if (from > period) {   // past whole periods nobody sees
            finish();
            t = std::floor(from / period) * period;
            if (on()) run = {at(t)};
        }
        while (left <= length - t) {
            const bool dot = left == 0.0;
            t += left;
            if (on() && dot && style.cap == StrokeCap::Butt) {
                run.clear();   // no length and no ends: nothing to see
                finish();
            } else if (on()) {
                // A dot is a dash too short to see, for the direction of its ends.
                const Point end = at(dot ? t + 1e-3 * style.width : t);
                if (end.x != run.back().x || end.y != run.back().y) {
                    run.push_back(end);
                } else if (dot && run.size() == 1) {
                    emit(std::as_const(run), false);
                }
                finish();
            }
            index = (index + 1) % pattern.size();
            left = pattern[index];
            if (on()) run = {at(t)};
            if (t > to) break;
        }
        if (t > to) {
            skip();
        } else {
            left -= length - t;
            if (on() && (b.x != run.back().x || b.y != run.back().y)) run.push_back(b);
        }
        walked += length;
    }
    if (closed && whole && on()) {
        emit(std::as_const(path), true);
        return;
    }
    if (first.size() > 1) {
        if (run.size() > 1) run.insert(run.end(), first.begin() + 1, first.end());
        else run = std::move(first);
    }
    if (run.size() > 1) emit(std::as_const(run), false);
}

// An arc as a line that stays within a tenth of a pixel of it. A full circle
// comes without its last point: draw it closed.
inline std::vector<Point> arcPoints(Point center, float radius, float startDegrees,
                                    float sweepDegrees, float pixel) {
    constexpr double kRadians = 3.14159265358979 / 180.0;
    const bool circle = std::abs(sweepDegrees) >= 360.f;
    const double start = startDegrees * kRadians;
    const double sweep = (circle ? std::copysign(360.0, sweepDegrees) : sweepDegrees) * kRadians;
    const double off = std::clamp(0.1 * pixel / radius, 1e-8, 0.1);
    const int n = std::clamp(static_cast<int>(std::ceil(std::abs(sweep) / (2.0 * std::acos(1.0 - off)))),
                             circle ? 8 : 1, 20000);
    std::vector<Point> out;
    out.reserve(static_cast<std::size_t>(n) + 1);
    for (int i = 0; i < (circle ? n : n + 1); ++i) {
        const double angle = start + sweep * i / n;
        out.push_back({static_cast<float>(center.x + radius * std::cos(angle)),
                       static_cast<float>(center.y + radius * std::sin(angle))});
    }
    return out;
}

} // namespace detail

} // namespace v1
} // namespace miune
