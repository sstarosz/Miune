// Miune — layout primitives: sizes, rects, and measurement constraints.
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace miune { inline namespace v1 {

struct Size {
    int w = 0;
    int h = 0;
};

// Axis-aligned rectangle in logical (DIP) coordinates.
struct Rect {
    int x = 0, y = 0, w = 0, h = 0;

    bool operator==(const Rect&) const = default;
    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
    bool intersects(const Rect& o) const {
        return x < o.right() && o.x < right() && y < o.bottom() && o.y < bottom();
    }
    int right() const { return x + w; }
    int bottom() const { return y + h; }

    // The common part of both; empty (w or h 0) when they do not overlap.
    Rect intersected(const Rect& o) const {
        const int x0 = std::max(x, o.x), y0 = std::max(y, o.y);
        return {x0, y0, std::max(0, std::min(right(), o.right()) - x0),
                std::max(0, std::min(bottom(), o.bottom()) - y0)};
    }

    // Larger by d on every side.
    Rect outset(int d) const { return {x - d, y - d, w + 2 * d, h + 2 * d}; }

    // Smallest rect covering both (empty rects are identity).
    Rect merged(const Rect& o) const {
        if (w <= 0 || h <= 0) return o;
        if (o.w <= 0 || o.h <= 0) return *this;
        const int x0 = std::min(x, o.x), y0 = std::min(y, o.y);
        const int x1 = std::max(right(), o.right());
        const int y1 = std::max(bottom(), o.bottom());
        return {x0, y0, x1 - x0, y1 - y0};
    }
};

// Compose-style measurement constraints. Unbounded axes use a large sentinel.
struct Constraints {
    int minW = 0;
    int maxW = 0;
    int minH = 0;
    int maxH = 0;

    static constexpr int kUnbounded = std::numeric_limits<int>::max() / 4;

    bool hasBoundedWidth() const { return maxW < kUnbounded; }
    bool hasBoundedHeight() const { return maxH < kUnbounded; }

    int clampW(int v) const { return std::clamp(v, minW, maxW); }
    int clampH(int v) const { return std::clamp(v, minH, maxH); }
    Size clamp(Size s) const { return {clampW(s.w), clampH(s.h)}; }
};

} // namespace v1
} // namespace miune
