// Miune — geometry for drawing: float points and rects, and 2D transforms.
// Layout works in whole DIPs (layout.hpp); drawing does not have to.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>

#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

// A point in canvas coordinates (DIPs).
struct Point {
    float x = 0.f;
    float y = 0.f;
};

// Axis-aligned rectangle with fractional coordinates. A layout Rect converts
// to it, and braces take any mix of ints and floats: {x * w, 0, 1, d.height()}.
struct RectF {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;

    constexpr RectF() = default;
    constexpr RectF(const Rect& r)
        : RectF(r.x, r.y, r.w, r.h) {}
    template <std::convertible_to<float> X, std::convertible_to<float> Y,
              std::convertible_to<float> W, std::convertible_to<float> H>
    constexpr RectF(const X& x_, const Y& y_, const W& w_, const H& h_)
        : x(static_cast<float>(x_)), y(static_cast<float>(y_)),
          w(static_cast<float>(w_)), h(static_cast<float>(h_)) {}

    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    constexpr bool empty() const { return !(w > 0.f && h > 0.f); }
    constexpr bool contains(Point p) const {
        return p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
    }
    // The common part of both; empty (w or h 0) when they do not overlap.
    constexpr RectF intersected(const RectF& o) const {
        const float x0 = std::max(x, o.x), y0 = std::max(y, o.y);
        return {x0, y0, std::max(0.f, std::min(right(), o.right()) - x0),
                std::max(0.f, std::min(bottom(), o.bottom()) - y0)};
    }
    // Every edge moved to the nearest whole DIP.
    Rect rounded() const {
        const int x0 = static_cast<int>(std::lround(x));
        const int y0 = static_cast<int>(std::lround(y));
        return {x0, y0, static_cast<int>(std::lround(right())) - x0,
                static_cast<int>(std::lround(bottom())) - y0};
    }
};

// A 2D affine transform: any mix of moving, scaling, rotating and skewing.
//
//   x' = a * x + c * y + tx
//   y' = b * x + d * y + ty
//
// p * q applies q first and then p, so a view that pans and zooms is
// Affine2D::translate(panX, panY) * Affine2D::scale(zoom).
struct Affine2D {
    float a = 1.f, b = 0.f, c = 0.f, d = 1.f, tx = 0.f, ty = 0.f;

    static constexpr Affine2D translate(float dx, float dy) {
        return {1.f, 0.f, 0.f, 1.f, dx, dy};
    }
    static constexpr Affine2D scale(float s) { return {s, 0.f, 0.f, s, 0.f, 0.f}; }
    static constexpr Affine2D scale(float sx, float sy) {
        return {sx, 0.f, 0.f, sy, 0.f, 0.f};
    }
    // Scales so that `pivot` stays where it is: zooming at the mouse is
    // view = Affine2D::scale(factor, {e.x, e.y}) * view.
    static constexpr Affine2D scale(float s, Point pivot) {
        return {s, 0.f, 0.f, s, pivot.x - s * pivot.x, pivot.y - s * pivot.y};
    }
    // Clockwise on the screen, like drawImage's rotation.
    static Affine2D rotate(float degrees, Point pivot = {}) {
        const float rad = degrees * 3.14159265358979f / 180.f;
        const float cs = std::cos(rad), sn = std::sin(rad);
        return {cs, sn, -sn, cs, pivot.x - cs * pivot.x + sn * pivot.y,
                pivot.y - sn * pivot.x - cs * pivot.y};
    }

    friend constexpr Affine2D operator*(const Affine2D& p, const Affine2D& q) {
        return {p.a * q.a + p.c * q.b,         p.b * q.a + p.d * q.b,
                p.a * q.c + p.c * q.d,         p.b * q.c + p.d * q.d,
                p.a * q.tx + p.c * q.ty + p.tx, p.b * q.tx + p.d * q.ty + p.ty};
    }
    bool operator==(const Affine2D&) const = default;

    constexpr Point apply(Point p) const {
        return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty};
    }
    // The smallest upright rect around the transformed r.
    constexpr RectF bounds(const RectF& r) const {
        const Point p[4] = {apply({r.x, r.y}), apply({r.right(), r.y}),
                            apply({r.x, r.bottom()}), apply({r.right(), r.bottom()})};
        const float x0 = std::min({p[0].x, p[1].x, p[2].x, p[3].x});
        const float y0 = std::min({p[0].y, p[1].y, p[2].y, p[3].y});
        return {x0, y0, std::max({p[0].x, p[1].x, p[2].x, p[3].x}) - x0,
                std::max({p[0].y, p[1].y, p[2].y, p[3].y}) - y0};
    }

    constexpr float determinant() const { return a * d - b * c; }
    // How much lengths grow; the average when x and y scale differently.
    // Line widths scale too: divide by this to keep one the same on screen.
    float scaleFactor() const { return std::sqrt(std::abs(determinant())); }

    // The transform that undoes this one: from the screen back to the content,
    // for example for a pointer position. A transform that flattens everything
    // (a scale of 0) cannot be undone; the result is then the identity.
    constexpr Affine2D inverse() const {
        const float det = determinant();
        if (det == 0.f) return {};
        const float ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
        return {ia, ib, ic, id, -(ia * tx + ic * ty), -(ib * tx + id * ty)};
    }
};

} // namespace v1
} // namespace miune
