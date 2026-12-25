// Miune — abstract rendering surface (backend-agnostic).
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/color.hpp"
#include "miune/core/geometry.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/mesh.hpp"
#include "miune/core/stroke.hpp"

namespace miune { inline namespace v1 {

enum class FontWeight : int { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };

struct Font {
    std::string family = "Segoe UI";
    float size = 14.f; // DIPs
    FontWeight weight = FontWeight::Regular;

    bool operator==(const Font&) const = default;
};

// A bitmap image: width x height pixels, 4 bytes each, RGBA with straight
// (not premultiplied) alpha, rows top to bottom. Copies share the pixels, so
// a Bitmap is cheap to pass around and to keep in a section; an edit
// through rgba() copies them first if they are shared. Backends upload a
// bitmap lazily when it is first drawn. Load one from a PNG with loadPng
// (png.hpp).
class Bitmap {
public:
    Bitmap() = default;
    Bitmap(int w, int h, std::vector<std::uint8_t> rgba)
        : w_(w), h_(h),
          rgba_(std::make_shared<std::vector<std::uint8_t>>(std::move(rgba))),
          contentId_(nextContentId()) {}
    int width() const { return w_; }
    int height() const { return h_; }
    const std::vector<std::uint8_t>& rgba() const {
        static const std::vector<std::uint8_t> none;
        return rgba_ ? *rgba_ : none;
    }
    // Mutable access counts as a content change (see contentId): take the
    // reference anew for each edit, and read through a const Bitmap. Other
    // copies keep the old pixels.
    std::vector<std::uint8_t>& rgba() {
        if (!rgba_) {
            rgba_ = std::make_shared<std::vector<std::uint8_t>>();
        } else if (rgba_.use_count() > 1) {
            rgba_ = std::make_shared<std::vector<std::uint8_t>>(*rgba_);
        }
        contentId_ = nextContentId();
        return *rgba_;
    }
    // Identifies the pixels, not the object: copies share it and an edit
    // changes it. Backends key their GPU copies by it.
    std::uint64_t contentId() const { return contentId_; }
    // Expires when no Bitmap holds these pixels any more: a backend can drop
    // its GPU copy then.
    std::weak_ptr<const void> lifetime() const { return rgba_; }
    bool empty() const { return w_ <= 0 || h_ <= 0 || !rgba_ || rgba_->empty(); }

private:
    int w_ = 0;
    int h_ = 0;
    std::shared_ptr<std::vector<std::uint8_t>> rgba_;
    std::uint64_t contentId_ = 0;

    static std::uint64_t nextContentId() {
        static std::atomic<std::uint64_t> next{0};   // bitmaps may load on threads
        return ++next;
    }
};

// Minimal 2D drawing surface. Implemented by Direct2D on Win32, by a Vulkan
// backend, and by a recording canvas in the headless tests.
class Canvas {
public:
    virtual ~Canvas() = default;

    // ---- backend lifecycle (windowed backends; no-ops elsewhere) --------
    // `hwnd` is an opaque native window handle (HWND on Win32).
    virtual bool init(void* hwnd) {
        (void)hwnd;
        return true;
    }
    virtual void resize(void* hwnd) { (void)hwnd; }
    virtual bool ok() const { return true; }

    virtual void beginFrame() = 0;
    virtual void endFrame() = 0;

    // Width/height in DIPs of the given text when rendered with the font. In
    // this and in drawText, a '\n' starts a new line.
    virtual Size measureText(std::string_view text, const Font& font) = 0;

    // Axis-aligned clipping. pushClip/popClip must be balanced (nesting is
    // allowed); drawing outside the clip region is discarded.
    virtual void pushClip(const Rect& r) = 0;
    virtual void popClip() = 0;

    virtual void fillRect(const Rect& r, Color c) = 0;
    virtual void fillRoundedRect(const Rect& r, float radius, Color c) = 0;
    virtual void strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) = 0;
    virtual void drawText(std::string_view text, const Font& font, Color c, int x, int y) = 0;

    // ---- fractional coordinates -------------------------------------------
    // The same calls at positions between whole DIPs. A canvas that only
    // implements the ones above draws at the nearest whole DIP.
    virtual void pushClip(const RectF& r) { pushClip(r.rounded()); }
    virtual void fillRect(const RectF& r, Color c) { fillRect(r.rounded(), c); }
    virtual void fillRoundedRect(const RectF& r, float radius, Color c) {
        fillRoundedRect(r.rounded(), radius, c);
    }
    virtual void strokeRoundedRect(const RectF& r, float radius, float strokeWidth,
                                   Color c) {
        strokeRoundedRect(r.rounded(), radius, strokeWidth, c);
    }
    virtual void drawText(std::string_view text, const Font& font, Color c, Point at) {
        drawText(text, font, c, static_cast<int>(std::lround(at.x)),
                 static_cast<int>(std::lround(at.y)));
    }

    // ---- transform --------------------------------------------------------
    // Everything drawn until the matching popTransform() goes through `m`,
    // and then through the transforms pushed before it. Line widths, corner
    // radii and text are scaled as well. A clip is always an upright rect: the
    // bounding box of the transformed one; it is fixed when it is pushed. A
    // popTransform() without a push is ignored.
    void pushTransform(const Affine2D& m) {
        outerTransforms_.push_back(transform_);
        transform_ = transform_ * m;
        transformChanged();
    }
    void popTransform() {
        if (outerTransforms_.empty()) return;
        transform_ = outerTransforms_.back();
        outerTransforms_.pop_back();
        transformChanged();
    }
    // All pushed transforms combined: from drawing coordinates to the canvas.
    const Affine2D& transform() const { return transform_; }

    // ---- extended primitives (maps, plots, scans) ------------------------
    // Draw a bitmap scaled/rotated into the destination rect. rotation is in
    // degrees around the pivot (pivotX/pivotY are fractions of dest: 0.5 =
    // center). Default no-ops so test canvases don't have to implement them.
    virtual void drawImage(const Bitmap& img, const Rect& dest,
                           float rotationDegrees = 0.f, float pivotX = 0.5f,
                           float pivotY = 0.5f) {
        (void)img;
        (void)dest;
        (void)rotationDegrees;
        (void)pivotX;
        (void)pivotY;
    }
    virtual void drawImage(const Bitmap& img, const RectF& dest,
                           float rotationDegrees = 0.f, float pivotX = 0.5f,
                           float pivotY = 0.5f) {
        drawImage(img, dest.rounded(), rotationDegrees, pivotX, pivotY);
    }
    // A connected polyline (list of at least two points): a solid line with
    // mitered corners, flat at both ends.
    virtual void drawPolyline(const std::vector<Point>& pts, Color c,
                              float width) {
        (void)pts;
        (void)c;
        (void)width;
    }
    // The same with dashes, other corners or other ends. Where a line crosses
    // itself, a translucent color shows only once. A canvas that only
    // implements the call above gets one for each dash.
    virtual void drawPolyline(const std::vector<Point>& pts, Color c,
                              const StrokeStyle& style) {
        drawRuns(pts, false, c, style);
    }
    // The line around a ring of points; the last one connects to the first.
    virtual void strokePolygon(const std::vector<Point>& pts, Color c,
                               const StrokeStyle& style) {
        drawRuns(pts, true, c, style);
    }
    // The line around a circle. Dashes start at the right and go clockwise.
    virtual void strokeCircle(Point center, float radius, Color c, const StrokeStyle& style) {
        if (!(radius > 0.f)) return;
        if (style.dash.empty()) {
            strokeRoundedRect(RectF{center.x - radius, center.y - radius, 2.f * radius,
                                    2.f * radius},
                              radius, style.width, c);
        } else {
            strokeArc(center, radius, 0.f, 360.f, c, style);
        }
    }
    // A part of it, in degrees: 0 is at the right, 90 at the bottom. It goes
    // clockwise, or the other way when the sweep is negative.
    virtual void strokeArc(Point center, float radius, float startDegrees, float sweepDegrees,
                           Color c, const StrokeStyle& style) {
        const float scale = transform().scaleFactor();
        if (!(radius > 0.f) || !(scale > 0.f) || !std::isfinite(scale) ||
            !std::isfinite(radius) || !std::isfinite(startDegrees) ||
            !std::isfinite(sweepDegrees) || sweepDegrees == 0.f)
            return;
        StrokeStyle smooth = style;
        smooth.join = StrokeJoin::Miter;   // its corners are too flat to see
        // Half a DIP is a pixel even at 200 %.
        const auto pts = detail::arcPoints(center, radius, startDegrees, sweepDegrees,
                                           0.5f / scale);
        if (std::abs(sweepDegrees) >= 360.f) strokePolygon(pts, c, smooth);
        else drawPolyline(pts, c, smooth);
    }
    // Filled circles at the given points.
    virtual void drawPoints(const std::vector<Point>& pts, Color c,
                            float radius) {
        (void)pts;
        (void)c;
        (void)radius;
    }
    // The inside of a ring of points (the last one connects to the first). It
    // may bend inwards, but should not cross itself. It is taken apart on
    // every call: for a large shape, or one with holes, keep a Mesh instead.
    virtual void fillPolygon(const std::vector<Point>& pts, Color c) {
        drawMesh(Mesh::polygon(pts), c);
    }
    // All triangles of the mesh, in one color. The GPU backends keep their copy
    // of it between frames, so a large mesh costs little to draw again.
    virtual void drawMesh(const Mesh& mesh, Color c) {
        (void)mesh;
        (void)c;
    }

protected:
    // Called when transform() has changed, for a backend that has to pass it
    // on. A backend that ignores the transform draws as if there were none.
    virtual void transformChanged() {}
    // Forgets transforms left pushed; a backend calls it in beginFrame().
    void resetTransform() {
        outerTransforms_.clear();
        transform_ = {};
        transformChanged();
    }

private:
    Affine2D transform_;
    std::vector<Affine2D> outerTransforms_;   // to go back to, oldest first

    void drawRuns(const std::vector<Point>& pts, bool ring, Color c, const StrokeStyle& style) {
        constexpr float kAll = 1e30f;
        detail::strokeRuns(pts, ring, style, 0.f, RectF{-kAll, -kAll, 2.f * kAll, 2.f * kAll},
                           [&](const std::vector<Point>& run, bool closed) {
                               if (run.size() < 2) return;
                               if (!closed) return drawPolyline(run, c, style.width);
                               std::vector<Point> around = run;
                               around.push_back(run.front());
                               drawPolyline(around, c, style.width);
                           });
    }
};

} // namespace v1
} // namespace miune
