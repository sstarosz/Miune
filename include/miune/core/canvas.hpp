// Miune — abstract rendering surface (backend-agnostic).
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/color.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

enum class FontWeight : int { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };

struct Font {
    std::string family = "Segoe UI";
    float size = 14.f; // DIPs
    FontWeight weight = FontWeight::Regular;

    bool operator==(const Font&) const = default;
};

// A loaded bitmap image (raw RGBA pixels). Owned by the caller; backends
// upload it lazily on first use. Small enough to copy around.
class Image {
public:
    Image() = default;
    Image(int w, int h, std::vector<std::uint8_t> rgba)
        : w_(w), h_(h), rgba_(std::move(rgba)), contentId_(nextContentId()) {}
    int width() const { return w_; }
    int height() const { return h_; }
    const std::vector<std::uint8_t>& rgba() const { return rgba_; }
    // Mutable access counts as a content change (see contentId): take the
    // reference anew for each edit, and read through a const Image.
    std::vector<std::uint8_t>& rgba() {
        contentId_ = nextContentId();
        return rgba_;
    }
    // Identifies the pixels, not the object: copies share it and an edit
    // changes it. Backends key their GPU copies by it.
    std::uint64_t contentId() const { return contentId_; }
    bool empty() const { return w_ <= 0 || h_ <= 0 || rgba_.empty(); }

private:
    int w_ = 0;
    int h_ = 0;
    std::vector<std::uint8_t> rgba_;
    std::uint64_t contentId_ = 0;

    static std::uint64_t nextContentId() {
        static std::atomic<std::uint64_t> next{0};   // images may load on threads
        return ++next;
    }
};

// A point in canvas coordinates (DIPs).
struct Point {
    float x = 0.f;
    float y = 0.f;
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

    // Width/height in DIPs of the given text when rendered with the font.
    virtual Size measureText(std::string_view text, const Font& font) = 0;

    // Axis-aligned clipping. pushClip/popClip must be balanced (nesting is
    // allowed); drawing outside the clip region is discarded.
    virtual void pushClip(const Rect& r) = 0;
    virtual void popClip() = 0;

    virtual void fillRect(const Rect& r, Color c) = 0;
    virtual void fillRoundedRect(const Rect& r, float radius, Color c) = 0;
    virtual void strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) = 0;
    virtual void drawText(std::string_view text, const Font& font, Color c, int x, int y) = 0;

    // ---- extended primitives (maps, plots, scans) ------------------------
    // Draw a bitmap scaled/rotated into the destination rect. rotation is in
    // degrees around the pivot (pivotX/pivotY are fractions of dest: 0.5 =
    // center). Default no-ops so test canvases don't have to implement them.
    virtual void drawImage(const Image& img, const Rect& dest,
                           float rotationDegrees = 0.f, float pivotX = 0.5f,
                           float pivotY = 0.5f) {
        (void)img;
        (void)dest;
        (void)rotationDegrees;
        (void)pivotX;
        (void)pivotY;
    }
    // A connected polyline (list of at least two points) with square caps.
    virtual void drawPolyline(const std::vector<Point>& pts, Color c,
                              float width) {
        (void)pts;
        (void)c;
        (void)width;
    }
    // Filled circles at the given points.
    virtual void drawPoints(const std::vector<Point>& pts, Color c,
                            float radius) {
        (void)pts;
        (void)c;
        (void)radius;
    }
};

} // namespace v1
} // namespace miune
