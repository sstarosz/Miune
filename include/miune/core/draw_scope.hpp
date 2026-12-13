// Miune — DrawScope: the drawing surface handed to a DrawArea's onDraw.
#pragma once

#include <concepts>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/geometry.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/mesh.hpp"
#include "miune/core/stroke.hpp"

namespace miune { inline namespace v1 {

// A Canvas seen through one element: (0, 0) is the top-left corner of the
// element's drawing area, width() x height() its size in DIPs, and nothing
// can be drawn outside of it. Only valid during the onDraw call that
// receives it.
class DrawScope {
public:
    // area: the drawing area in canvas coordinates.
    DrawScope(Canvas& cv, const Rect& area)
        : cv_(cv), area_(area),
          origin_{static_cast<float>(area.x), static_cast<float>(area.y)} {
        cv_.pushClip(area_);
    }
    // Also closes the clips and transforms an onDraw left open (it may have
    // thrown), so the rest of the frame is unaffected.
    ~DrawScope() {
        while (openTransforms_ > 0) popTransform();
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
    void pushClip(const RectF& r) {
        cv_.pushClip(toCanvas(r));
        ++openClips_;
    }
    void popClip() {
        if (openClips_ == 0) return;
        --openClips_;
        cv_.popClip();
    }

    // Draw through `m` until the matching popTransform(): m maps the
    // coordinates used from here on to the ones used so far. Nesting is
    // allowed; a popTransform() without a push is ignored. Line widths, corner
    // radii, text and clips are transformed too (see Canvas::pushTransform).
    void pushTransform(const Affine2D& m) {
        // The outermost transform also moves (0, 0) to the element's corner.
        cv_.pushTransform(openTransforms_ == 0
                              ? Affine2D::translate(origin_.x, origin_.y) * m
                              : m);
        ++openTransforms_;
    }
    void popTransform() {
        if (openTransforms_ == 0) return;
        --openTransforms_;
        cv_.popTransform();
    }

    // ---- primitives: as on Canvas, in local coordinates ------------------
    void fillRect(const RectF& r, Color c) { cv_.fillRect(toCanvas(r), c); }
    void fillRoundedRect(const RectF& r, float radius, Color c) {
        cv_.fillRoundedRect(toCanvas(r), radius, c);
    }
    void strokeRoundedRect(const RectF& r, float radius, float strokeWidth, Color c) {
        cv_.strokeRoundedRect(toCanvas(r), radius, strokeWidth, c);
    }
    template <std::convertible_to<float> X, std::convertible_to<float> Y>
    void drawText(std::string_view text, const Font& font, Color c, const X& x,
                  const Y& y) {
        const Point o = offset();
        cv_.drawText(text, font, c,
                     Point{static_cast<float>(x) + o.x, static_cast<float>(y) + o.y});
    }
    void drawImage(const Bitmap& img, const RectF& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) {
        cv_.drawImage(img, toCanvas(dest), rotationDegrees, pivotX, pivotY);
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, float width) {
        cv_.drawPolyline(toCanvas(pts), c, width);
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, const StrokeStyle& style) {
        cv_.drawPolyline(toCanvas(pts), c, style);
    }
    void strokePolygon(const std::vector<Point>& pts, Color c, const StrokeStyle& style = {}) {
        cv_.strokePolygon(toCanvas(pts), c, style);
    }
    void strokeCircle(Point center, float radius, Color c, const StrokeStyle& style = {}) {
        cv_.strokeCircle(toCanvas(center), radius, c, style);
    }
    void strokeArc(Point center, float radius, float startDegrees, float sweepDegrees, Color c,
                   const StrokeStyle& style = {}) {
        cv_.strokeArc(toCanvas(center), radius, startDegrees, sweepDegrees, c, style);
    }
    void drawPoints(const std::vector<Point>& pts, Color c, float radius) {
        cv_.drawPoints(toCanvas(pts), c, radius);
    }
    void fillPolygon(const std::vector<Point>& pts, Color c) {
        cv_.fillPolygon(toCanvas(pts), c);
    }
    void drawMesh(const Mesh& mesh, Color c) {
        if (openTransforms_ > 0) return cv_.drawMesh(mesh, c);
        cv_.pushTransform(Affine2D::translate(origin_.x, origin_.y));
        cv_.drawMesh(mesh, c);
        cv_.popTransform();
    }

private:
    Canvas& cv_;
    Rect area_;
    Point origin_;   // the area's top-left corner
    int openClips_ = 0;
    int openTransforms_ = 0;
    std::vector<Point> scratch_;   // translated points, reused between calls

    // What to add to local coordinates: a pushed transform has it built in.
    Point offset() const { return openTransforms_ > 0 ? Point{} : origin_; }
    RectF toCanvas(const RectF& r) const {
        const Point o = offset();
        return {r.x + o.x, r.y + o.y, r.w, r.h};
    }
    Point toCanvas(Point p) const {
        const Point o = offset();
        return {p.x + o.x, p.y + o.y};
    }
    const std::vector<Point>& toCanvas(const std::vector<Point>& pts) {
        if (openTransforms_ > 0) return pts;
        scratch_.clear();
        scratch_.reserve(pts.size());
        for (const Point& p : pts) scratch_.push_back({p.x + origin_.x, p.y + origin_.y});
        return scratch_;
    }
};

} // namespace v1
} // namespace miune
