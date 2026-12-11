// Miune — DrawScope: the drawing surface handed to a DrawArea's onDraw.
#pragma once

#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

// A Canvas seen through one element: (0, 0) is the top-left corner of the
// element's drawing area, width() x height() its size in DIPs, and nothing
// can be drawn outside of it. Only valid during the onDraw call that
// receives it.
class DrawScope {
public:
    // area: the drawing area in canvas coordinates.
    DrawScope(Canvas& cv, const Rect& area) : cv_(cv), area_(area) {
        cv_.pushClip(area_);
    }
    // Also closes the clips an onDraw left open (it may have thrown), so the
    // rest of the frame is unaffected.
    ~DrawScope() {
        while (openClips_ > 0) popClip();
        cv_.popClip();
    }
    DrawScope(const DrawScope&) = delete;
    DrawScope& operator=(const DrawScope&) = delete;

    int width() const { return area_.w; }
    int height() const { return area_.h; }
    Size size() const { return {area_.w, area_.h}; }

    Size measureText(std::string_view text, const Font& font) {
        return cv_.measureText(text, font);
    }

    // Narrow the clip further. Nesting is allowed; a popClip() without a
    // matching pushClip() is ignored.
    void pushClip(const Rect& r) {
        cv_.pushClip(toCanvas(r));
        ++openClips_;
    }
    void popClip() {
        if (openClips_ == 0) return;
        --openClips_;
        cv_.popClip();
    }

    // ---- primitives: as on Canvas, in local coordinates ------------------
    void fillRect(const Rect& r, Color c) { cv_.fillRect(toCanvas(r), c); }
    void fillRoundedRect(const Rect& r, float radius, Color c) {
        cv_.fillRoundedRect(toCanvas(r), radius, c);
    }
    void strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) {
        cv_.strokeRoundedRect(toCanvas(r), radius, strokeWidth, c);
    }
    void drawText(std::string_view text, const Font& font, Color c, int x, int y) {
        cv_.drawText(text, font, c, area_.x + x, area_.y + y);
    }
    void drawImage(const Image& img, const Rect& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) {
        cv_.drawImage(img, toCanvas(dest), rotationDegrees, pivotX, pivotY);
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, float width) {
        cv_.drawPolyline(toCanvas(pts), c, width);
    }
    void drawPoints(const std::vector<Point>& pts, Color c, float radius) {
        cv_.drawPoints(toCanvas(pts), c, radius);
    }

private:
    Canvas& cv_;
    Rect area_;
    int openClips_ = 0;
    std::vector<Point> scratch_;   // translated points, reused between calls

    Rect toCanvas(const Rect& r) const {
        return {area_.x + r.x, area_.y + r.y, r.w, r.h};
    }
    const std::vector<Point>& toCanvas(const std::vector<Point>& pts) {
        const float dx = static_cast<float>(area_.x);
        const float dy = static_cast<float>(area_.y);
        scratch_.clear();
        scratch_.reserve(pts.size());
        for (const Point& p : pts) scratch_.push_back({p.x + dx, p.y + dy});
        return scratch_;
    }
};

} // namespace v1
} // namespace miune
