// Miune — visual test harness.
//
// A software rasterizer (RasterCanvas) that renders the scene into an RGBA
// pixel buffer with NO GPU and NO window, plus a minimal PNG golden-image
// reader/writer (RGBA, stored deflate blocks — dependency-free) and
// expectGolden()/expectPixel() helpers.
//
// Text is drawn with a tiny embedded 5x7 bitmap font so rendering is
// deterministic on every machine (unlike real font rasterization). Glyph
// shapes are placeholders — what matters for regression is that different
// text produces different pixels, and that layout/colors/positions match.
//
// Golden files live in tests/visual/golden/. Run the test with --update to
// (re)generate them.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"

namespace miune { inline namespace v1 {
namespace visualtest {

inline bool g_updateGoldens = false;

// ---------------------------------------------------------------------------
// RasterCanvas — paints into a row-major RGBA pixel buffer.
// ---------------------------------------------------------------------------
class RasterCanvas : public Canvas {
public:
    std::vector<uint32_t> pixels;   // RGBA (8 bits per channel), row-major
    std::vector<std::string> ops;   // same paint log format as RecordingCanvas
    int width = 0;
    int height = 0;
    int frames = 0;

    using Canvas::resize;
    void resize(int w, int h) {
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    }

    void beginFrame() override {
        ++frames;
        std::fill(pixels.begin(), pixels.end(), 0u);
        clips_.clear();
        resetTransform();
    }
    void endFrame() override {}

    Size measureText(std::string_view text, const Font&) override {
        // Same deterministic metrics as RecordingCanvas (7 px/char, 14 tall),
        // so layout in visual tests matches the headless layout tests.
        const std::size_t newline = text.find('\n');
        if (newline == std::string_view::npos) {
            return Size{static_cast<int>(text.size()) * 7, 14};
        }
        const Size below = measureText(text.substr(newline + 1), {});
        return Size{std::max(static_cast<int>(newline) * 7, below.w), 14 + below.h};
    }

    // The whole-DIP calls draw what the fractional ones do.
    void pushClip(const Rect& r) override { pushClip(RectF(r)); }
    void fillRect(const Rect& r, Color c) override { fillRect(RectF(r), c); }
    void fillRoundedRect(const Rect& r, float rad, Color c) override {
        fillRoundedRect(RectF(r), rad, c);
    }
    void strokeRoundedRect(const Rect& r, float rad, float strokeWidth, Color c) override {
        strokeRoundedRect(RectF(r), rad, strokeWidth, c);
    }
    void drawText(std::string_view text, const Font& f, Color c, int x, int y) override {
        drawText(text, f, c, Point{static_cast<float>(x), static_cast<float>(y)});
    }
    void drawImage(const Bitmap& img, const Rect& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) override {
        drawImage(img, RectF(dest), rotationDegrees, pivotX, pivotY);
    }

    void pushClip(const RectF& r) override {
        ops.push_back("clip " + str(r));
        clips_.push_back(transform().bounds(r).rounded());
    }
    void popClip() override {
        ops.push_back("unclip");
        if (!clips_.empty()) clips_.pop_back();
    }

    uint32_t pixelAt(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return 0;
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + x];
    }

    void fillRect(const RectF& r, Color c) override {
        ops.push_back("fillRect " + str(r) + " #" + hex(c));
        paint(r, transform(), [&](Point) { return &c; });
    }

    void fillRoundedRect(const RectF& r, float rad, Color c) override {
        ops.push_back("fillRound " + str(r) + " r" + std::to_string((int)rad) +
                      " #" + hex(c));
        paint(r, transform(),
              [&](Point p) { return insideRounded(p, r, rad) ? &c : nullptr; });
    }

    void strokeRoundedRect(const RectF& r, float rad, float strokeWidth, Color c) override {
        ops.push_back("strokeRound " + str(r) + " r" + std::to_string((int)rad) +
                      " w" + std::to_string((int)strokeWidth) + " #" + hex(c));
        const RectF inner{r.x + std::floor(strokeWidth), r.y + std::floor(strokeWidth),
                          r.w - std::floor(2.f * strokeWidth),
                          r.h - std::floor(2.f * strokeWidth)};
        paint(r, transform(), [&](Point p) {
            return insideRounded(p, r, rad) && !insideRounded(p, inner, rad) ? &c : nullptr;
        });
    }

    void drawText(std::string_view text, const Font&, Color c, Point at) override {
        ops.push_back("text[" + std::string(text) + "]@" + num(at.x) + "," +
                      num(at.y) + " #" + hex(c));
        for (std::size_t newline = text.find('\n'); newline != std::string_view::npos;
             newline = text.find('\n')) {
            paintLine(text.substr(0, newline), c, at);
            text.remove_prefix(newline + 1);
            at.y += 14;
        }
        paintLine(text, c, at);
    }

    void paintLine(std::string_view text, Color c, Point at) {
        // Glyph cell is 7x14 (matches measureText); the 5x7 glyph is centered.
        constexpr int kCellW = 7, kCellH = 14, kGlyphH = 7;
        const RectF box{at.x, at.y + (kCellH - kGlyphH) / 2,
                        kCellW * static_cast<int>(text.size()), kGlyphH};
        paint(box, transform(), [&](Point p) -> const Color* {
            const int col = static_cast<int>(p.x - box.x);
            const int row = static_cast<int>(p.y - box.y);
            const uint8_t* rows = fontGlyph(text[static_cast<size_t>(col / kCellW)]);
            if (!rows || col % kCellW >= 5) return nullptr;
            return rows[row] & (1u << (col % kCellW)) ? &c : nullptr;
        });
    }

    void drawImage(const Bitmap& img, const RectF& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) override {
        ops.push_back("image[" + std::to_string(img.width()) + "x" +
                      std::to_string(img.height()) + "]@" + str(dest) +
                      " rot" + std::to_string((int)rotationDegrees));
        const int iw = img.width(), ih = img.height();
        if (iw <= 0 || ih <= 0 || dest.empty()) return;
        const auto& rgba = img.rgba();
        Affine2D m = transform();
        if (rotationDegrees != 0.f) {
            m = m * Affine2D::rotate(rotationDegrees, {dest.x + dest.w * pivotX,
                                                       dest.y + dest.h * pivotY});
        }
        Color col;
        paint(dest, m, [&](Point p) {
            // Bilinear sample (matching the GPU's linear filter).
            const float tx = (p.x - dest.x) / dest.w * iw - 0.5f;
            const float ty = (p.y - dest.y) / dest.h * ih - 0.5f;
            const int ix = static_cast<int>(std::floor(tx));
            const int iy = static_cast<int>(std::floor(ty));
            const float ax = tx - ix, ay = ty - iy;
            auto texel = [&](int x, int y, int ch) {
                return static_cast<float>(
                    rgba[(static_cast<size_t>(std::clamp(y, 0, ih - 1)) * iw +
                          std::clamp(x, 0, iw - 1)) * 4 + ch]);
            };
            auto sample = [&](int ch) {
                const float top = texel(ix, iy, ch) * (1.f - ax) + texel(ix + 1, iy, ch) * ax;
                const float bottom = texel(ix, iy + 1, ch) * (1.f - ax) +
                                     texel(ix + 1, iy + 1, ch) * ax;
                return static_cast<uint8_t>(top * (1.f - ay) + bottom * ay + 0.5f);
            };
            col = Color{sample(0), sample(1), sample(2), 255};   // opaque image
            return &col;
        });
    }

    void drawPolyline(const std::vector<Point>& pts, Color c, float width) override {
        ops.push_back("polyline[" + std::to_string(pts.size()) + "] w" +
                      std::to_string((int)width) + " #" + hex(c));
        if (pts.size() < 2) return;
        const float half = width * 0.5f;
        for (size_t i = 1; i < pts.size(); ++i) {
            const Point& a = pts[i - 1];
            const Point& b = pts[i];
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-4f) continue;
            const RectF box{std::min(a.x, b.x) - half, std::min(a.y, b.y) - half,
                            std::fabs(dx) + width, std::fabs(dy) + width};
            paint(box, transform(), [&](Point p) {
                // Distance to the segment.
                const float t = std::clamp(
                    ((p.x - a.x) * dx + (p.y - a.y) * dy) / (len * len), 0.f, 1.f);
                const float ddx = p.x - (a.x + t * dx), ddy = p.y - (a.y + t * dy);
                return ddx * ddx + ddy * ddy <= half * half ? &c : nullptr;
            });
        }
    }

    // Whether a pixel is covered is decided by its center, and for all dashes
    // at once, so a translucent color shows once.
    void drawPolyline(const std::vector<Point>& pts, Color c, const StrokeStyle& s) override {
        stroke(pts, false, c, s);
    }
    void strokePolygon(const std::vector<Point>& pts, Color c, const StrokeStyle& s) override {
        stroke(pts, true, c, s);
    }

    void drawPoints(const std::vector<Point>& pts, Color c, float radius) override {
        ops.push_back("points[" + std::to_string(pts.size()) + "] r" +
                      std::to_string((int)radius) + " #" + hex(c));
        for (const Point& o : pts) {
            paint({o.x - radius, o.y - radius, radius * 2.f, radius * 2.f}, transform(),
                  [&](Point p) {
                      const float dx = p.x - o.x, dy = p.y - o.y;
                      return dx * dx + dy * dy <= radius * radius ? &c : nullptr;
                  });
        }
    }

    void fillPolygon(const std::vector<Point>& pts, Color c) override {
        ops.push_back("polygon[" + std::to_string(pts.size()) + "] #" + hex(c));
        if (pts.size() < 3) return;
        RectF box{pts[0].x, pts[0].y, 0, 0};
        for (const Point& p : pts) {
            const float x1 = std::max(box.right(), p.x), y1 = std::max(box.bottom(), p.y);
            box.x = std::min(box.x, p.x), box.y = std::min(box.y, p.y);
            box.w = x1 - box.x, box.h = y1 - box.y;
        }
        paint(box, transform(),
              [&](Point p) { return winding(p, pts) % 2 != 0 ? &c : nullptr; });
    }

    void drawMesh(const Mesh& mesh, Color c) override {
        ops.push_back("mesh[" + std::to_string(mesh.indices().size() / 3) + "] #" + hex(c));
        const auto rings = mesh.outline();
        paint(mesh.bounds(), transform(), [&](Point p) {
            int n = 0;
            for (const auto& ring : rings) n += winding(p, ring);
            return n != 0 ? &c : nullptr;
        });
    }

    static std::string hex(Color c) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%02X%02X%02X", c.r, c.g, c.b);
        return buf;
    }

private:
    // "1.5" / "2": whole numbers without decimals, as the goldens' paint logs.
    static std::string num(float v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", v);
        return buf;
    }
    static std::string str(const RectF& r) {
        return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
    }

    // Colors the pixels whose center lies in `r` transformed by `m`.
    // color(p) gets that center in the coordinates of r; nullptr = leave it.
    template <typename F>
    void paint(const RectF& r, const Affine2D& m, F&& color) {
        if (m.determinant() == 0.f) return;
        const Affine2D back = m.inverse();
        const RectF box = m.bounds(r).intersected(RectF{0, 0, width, height});
        for (int y = static_cast<int>(box.y); y < static_cast<int>(std::ceil(box.bottom())); ++y) {
            for (int x = static_cast<int>(box.x); x < static_cast<int>(std::ceil(box.right())); ++x) {
                const Point p = back.apply({x + 0.5f, y + 0.5f});
                if (!r.contains(p)) continue;
                if (const Color* c = color(p)) setPixel(x, y, *c);
            }
        }
    }

    void stroke(const std::vector<Point>& pts, bool ring, Color c, const StrokeStyle& s) {
        ops.push_back("stroke[" + std::to_string(pts.size()) + "] w" + num(s.width) + " #" + hex(c));
        struct Run {
            std::vector<Point> pts;
            bool closed;
            RectF reach;   // nothing outside it is on this run's stroke
        };
        std::vector<Run> runs;
        const RectF all{0, 0, width, height};
        if (transform().determinant() == 0.f) return;
        RectF seen = transform().inverse().bounds(all);
        const float room = 4.f * s.width;
        seen = {seen.x - room, seen.y - room, seen.w + 2.f * room, seen.h + 2.f * room};
        detail::strokeRuns(pts, ring, s, 1.f / transform().scaleFactor(), seen,
                           [&](const std::vector<Point>& r, bool closed) {
                               runs.push_back({r, closed, reach(r, s)});
                           });
        if (runs.empty()) return;
        // Only the pixels near a run are tested, which keeps long plot lines fast.
        RectF area = runs[0].reach;
        for (const Run& r : runs) area = united(area, r.reach);
        paint(area, transform(), [&](Point p) -> const Color* {
            for (const Run& r : runs)
                if (r.reach.contains(p) && onStroke(p, r.pts, r.closed, s)) return &c;
            return nullptr;
        });
    }

    // The bounds of a run, grown by the farthest a stroke reaches past its
    // points: a miter tip, or half the width for caps and round joins.
    static RectF reach(const std::vector<Point>& r, const StrokeStyle& s) {
        RectF box{r[0].x, r[0].y, 0, 0};
        for (const Point& p : r) box = united(box, RectF{p.x, p.y, 0, 0});
        const float grow = s.width / 2.f * std::max(kMiterLimit, 2.f) + 1.f;   // as in onStroke
        return {box.x - grow, box.y - grow, box.w + 2.f * grow, box.h + 2.f * grow};
    }
    static RectF united(const RectF& a, const RectF& b) {
        const float x = std::min(a.x, b.x), y = std::min(a.y, b.y);
        return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
    }

    static bool onStroke(Point p, const std::vector<Point>& r, bool closed, const StrokeStyle& s) {
        const float half = s.width / 2.f;
        const std::size_t n = r.size(), segments = closed ? n : n - 1;
        const auto reached = [&](Point o) { return std::hypot(p.x - o.x, p.y - o.y) <= half; };
        if (n == 1)
            return s.cap == StrokeCap::Round    ? reached(r[0])
                   : s.cap == StrokeCap::Square ? std::abs(p.x - r[0].x) <= half &&
                                                      std::abs(p.y - r[0].y) <= half
                                                : false;
        if (!closed && s.cap == StrokeCap::Round && (reached(r.front()) || reached(r.back()))) return true;
        const auto direction = [&](std::size_t i) {
            const Point a = r[i], b = r[(i + 1) % n];
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            return Point{(b.x - a.x) / length, (b.y - a.y) / length};
        };
        const float grow = half * std::max(kMiterLimit, 2.f) + 1.f;
        for (std::size_t i = 0; i < segments; ++i) {
            const Point a = r[i], b = r[(i + 1) % n];
            // Too far from this segment, and from the corner at a, to be on either.
            if (p.x < std::min(a.x, b.x) - grow || p.x > std::max(a.x, b.x) + grow ||
                p.y < std::min(a.y, b.y) - grow || p.y > std::max(a.y, b.y) + grow)
                continue;
            const Point u = direction(i);
            const float x = (p.x - a.x) * u.x + (p.y - a.y) * u.y;
            const float y = (p.y - a.y) * u.x - (p.x - a.x) * u.y;
            const float end = s.cap == StrokeCap::Square && !closed ? half : 0.f;
            const float from = i == 0 ? -end : 0.f, to = i + 1 == segments ? end : 0.f;
            if (std::abs(y) <= half && x >= from && x <= std::hypot(b.x - a.x, b.y - a.y) + to)
                return true;
            if (i == 0 && !closed) continue;
            // The corner at a.
            if (s.join == StrokeJoin::Round && reached(a)) return true;
            const Point w = direction((i + segments - 1) % segments);
            const float side = w.x * u.y - w.y * u.x > 0.f ? -1.f : 1.f;
            const Point n1{-w.y * side, w.x * side}, n2{-u.y * side, u.x * side};
            const float cosHalf = std::sqrt(std::max(0.f, (1.f + w.x * u.x + w.y * u.y) / 2.f));
            if (cosHalf < 1e-3f) continue;
            const float tip = half / cosHalf;
            const Point up{(n1.x + n2.x) / (2.f * cosHalf), (n1.y + n2.y) / (2.f * cosHalf)};
            std::vector<Point> piece = {a, {a.x + n1.x * half, a.y + n1.y * half}};
            if (s.join == StrokeJoin::Miter && 1.f / cosHalf <= kMiterLimit)
                piece.push_back({a.x + up.x * tip, a.y + up.y * tip});
            piece.push_back({a.x + n2.x * half, a.y + n2.y * half});
            if (winding(p, piece) != 0) return true;
        }
        return false;
    }

    // How many times the ring goes around p.
    static int winding(Point p, const std::vector<Point>& ring) {
        int n = 0;
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
            const Point &a = ring[j], &b = ring[i];
            if ((a.y > p.y) == (b.y > p.y)) continue;
            const bool left =
                p.x < a.x + (p.y - a.y) / (b.y - a.y) * (b.x - a.x);
            if (left) n += b.y > a.y ? 1 : -1;
        }
        return n;
    }

    std::vector<Rect> clips_;   // clip stack (pixels outside any clip are dropped)

    bool clipped(int x, int y) const {
        for (const Rect& r : clips_) {
            if (!r.contains(x, y)) return false;
        }
        return true;
    }

    static bool insideRounded(Point p, const RectF& r, float rad) {
        if (!r.contains(p)) return false;
        if (rad <= 0.f) return true;
        // The inside of a ring may be too small for the radius of the outside.
        rad = std::min({rad, r.w / 2.f, r.h / 2.f});
        // Not std::clamp: rounding may put the two limits in the wrong order.
        const float dx = p.x - std::max(r.x + rad, std::min(p.x, r.right() - rad));
        const float dy = p.y - std::max(r.y + rad, std::min(p.y, r.bottom() - rad));
        return dx * dx + dy * dy <= rad * rad;
    }

    void setPixel(int x, int y, Color c) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        if (!clipped(x, y)) return;
        uint32_t& dst = pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + x];
        if (c.a == 255) {
            dst = c.toARGB();
            return;
        }
        if (c.a == 0) return;
        const float a = static_cast<float>(c.a) / 255.f;
        const float ia = 1.f - a;
        const uint8_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
        const uint8_t nr = static_cast<uint8_t>(c.r * a + dr * ia);
        const uint8_t ng = static_cast<uint8_t>(c.g * a + dg * ia);
        const uint8_t nb = static_cast<uint8_t>(c.b * a + db * ia);
        dst = (0xFFu << 24) | (uint32_t{nr} << 16) | (uint32_t{ng} << 8) | nb;
    }

    // Embedded 5x7 font (rows, bit0 = leftmost column). Lowercase maps to
    // uppercase; unsupported characters render nothing.
    static const uint8_t* fontGlyph(char c) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        switch (c) {
            case ' ': { static const uint8_t g[7] = {0,0,0,0,0,0,0}; return g; }
            case '!': { static const uint8_t g[7] = {0x04,0x04,0x04,0x04,0x04,0x00,0x04}; return g; }
            case '"': { static const uint8_t g[7] = {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}; return g; }
            case '%': { static const uint8_t g[7] = {0x19,0x1A,0x02,0x04,0x08,0x16,0x13}; return g; }
            case '\'': { static const uint8_t g[7] = {0x04,0x04,0x08,0x00,0x00,0x00,0x00}; return g; }
            case '(': { static const uint8_t g[7] = {0x02,0x04,0x08,0x08,0x08,0x04,0x02}; return g; }
            case ')': { static const uint8_t g[7] = {0x08,0x04,0x02,0x02,0x02,0x04,0x08}; return g; }
            case '+': { static const uint8_t g[7] = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}; return g; }
            case ',': { static const uint8_t g[7] = {0x00,0x00,0x00,0x00,0x0C,0x04,0x08}; return g; }
            case '-': { static const uint8_t g[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; return g; }
            case '.': { static const uint8_t g[7] = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}; return g; }
            case '/': { static const uint8_t g[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10}; return g; }
            case ':': { static const uint8_t g[7] = {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}; return g; }
            case '_': { static const uint8_t g[7] = {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}; return g; }
            case '0': { static const uint8_t g[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; return g; }
            case '1': { static const uint8_t g[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; return g; }
            case '2': { static const uint8_t g[7] = {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}; return g; }
            case '3': { static const uint8_t g[7] = {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}; return g; }
            case '4': { static const uint8_t g[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; return g; }
            case '5': { static const uint8_t g[7] = {0x1F,0x10,0x1E,0x01,0x01,0x01,0x1E}; return g; }
            case '6': { static const uint8_t g[7] = {0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E}; return g; }
            case '7': { static const uint8_t g[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; return g; }
            case '8': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; return g; }
            case '9': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E}; return g; }
            case 'A': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; return g; }
            case 'B': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; return g; }
            case 'C': { static const uint8_t g[7] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; return g; }
            case 'D': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}; return g; }
            case 'E': { static const uint8_t g[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; return g; }
            case 'F': { static const uint8_t g[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; return g; }
            case 'G': { static const uint8_t g[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}; return g; }
            case 'H': { static const uint8_t g[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; return g; }
            case 'I': { static const uint8_t g[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}; return g; }
            case 'J': { static const uint8_t g[7] = {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}; return g; }
            case 'K': { static const uint8_t g[7] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11}; return g; }
            case 'L': { static const uint8_t g[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; return g; }
            case 'M': { static const uint8_t g[7] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; return g; }
            case 'N': { static const uint8_t g[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11}; return g; }
            case 'O': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; return g; }
            case 'P': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; return g; }
            case 'Q': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}; return g; }
            case 'R': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; return g; }
            case 'S': { static const uint8_t g[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; return g; }
            case 'T': { static const uint8_t g[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; return g; }
            case 'U': { static const uint8_t g[7] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; return g; }
            case 'V': { static const uint8_t g[7] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}; return g; }
            case 'W': { static const uint8_t g[7] = {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}; return g; }
            case 'X': { static const uint8_t g[7] = {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}; return g; }
            case 'Y': { static const uint8_t g[7] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}; return g; }
            case 'Z': { static const uint8_t g[7] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; return g; }
            default: return nullptr;
        }
    }
};

// ---------------------------------------------------------------------------
// Minimal PNG (RGBA, color type 6, stored deflate blocks) — no dependencies.
// ---------------------------------------------------------------------------
namespace png {

inline uint32_t crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

inline void putU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

inline void putChunk(std::vector<uint8_t>& out, const char type[4],
                     const uint8_t* data, size_t len) {
    std::vector<uint8_t> body(type, type + 4);
    if (data && len) body.insert(body.end(), data, data + len);
    putU32(out, static_cast<uint32_t>(len));
    out.insert(out.end(), body.begin(), body.end());
    putU32(out, crc32(body.data(), body.size()));
}

inline bool writePng(const std::string& path, int w, int h, const uint32_t* rgba) {
    if (w <= 0 || h <= 0) return false;
    std::vector<uint8_t> out;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    out.insert(out.end(), sig, sig + 8);

    uint8_t ihdr[13] = {};
    ihdr[0] = static_cast<uint8_t>((w >> 24) & 0xFF);
    ihdr[1] = static_cast<uint8_t>((w >> 16) & 0xFF);
    ihdr[2] = static_cast<uint8_t>((w >> 8) & 0xFF);
    ihdr[3] = static_cast<uint8_t>(w & 0xFF);
    ihdr[4] = static_cast<uint8_t>((h >> 24) & 0xFF);
    ihdr[5] = static_cast<uint8_t>((h >> 16) & 0xFF);
    ihdr[6] = static_cast<uint8_t>((h >> 8) & 0xFF);
    ihdr[7] = static_cast<uint8_t>(h & 0xFF);
    ihdr[8] = 8;   // bit depth
    ihdr[9] = 6;   // color type: RGBA
    putChunk(out, "IHDR", ihdr, 13);

    // Raw scanlines: one filter byte (0) per row + width*4 RGBA bytes.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (static_cast<size_t>(w) * 4 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint32_t* row = rgba + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            const uint32_t p = row[x];
            raw.push_back(static_cast<uint8_t>((p >> 24) & 0xFF));
            raw.push_back(static_cast<uint8_t>((p >> 16) & 0xFF));
            raw.push_back(static_cast<uint8_t>((p >> 8) & 0xFF));
            raw.push_back(static_cast<uint8_t>(p & 0xFF));
        }
    }

    // zlib stream with stored (uncompressed) deflate blocks.
    std::vector<uint8_t> idat;
    idat.push_back(0x78);
    idat.push_back(0x01);
    size_t off = 0;
    do {
        const size_t len = std::min<size_t>(65535, raw.size() - off);
        const bool final = (off + len >= raw.size());
        idat.push_back(final ? 0x01 : 0x00);
        idat.push_back(static_cast<uint8_t>(len & 0xFF));
        idat.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        idat.push_back(static_cast<uint8_t>((~len) & 0xFF));
        idat.push_back(static_cast<uint8_t>(((~len) >> 8) & 0xFF));
        idat.insert(idat.end(), raw.begin() + static_cast<ptrdiff_t>(off),
                    raw.begin() + static_cast<ptrdiff_t>(off + len));
        off += len;
    } while (off < raw.size());
    // Adler-32 of the raw data, big endian.
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    const uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) idat.push_back(static_cast<uint8_t>(adler >> s));
    putChunk(out, "IDAT", idat.data(), idat.size());
    putChunk(out, "IEND", nullptr, 0);

    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const size_t n = fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    return n == out.size();
}

inline bool readPng(const std::string& path, int& w, int& h,
                    std::vector<uint32_t>& rgba) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);

    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 8 || std::memcmp(bytes.data(), sig, 8) != 0) return false;

    size_t pos = 8;
    w = h = 0;
    std::vector<uint8_t> idat;
    bool haveIHDR = false, haveIEND = false;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = (uint32_t{bytes[pos]} << 24) |
                             (uint32_t{bytes[pos + 1]} << 16) |
                             (uint32_t{bytes[pos + 2]} << 8) | bytes[pos + 3];
        const char type[5] = {static_cast<char>(bytes[pos + 4]),
                              static_cast<char>(bytes[pos + 5]),
                              static_cast<char>(bytes[pos + 6]),
                              static_cast<char>(bytes[pos + 7]), '\0'};
        const uint8_t* data = bytes.data() + pos + 8;
        if (std::strcmp(type, "IHDR") == 0) {
            if (len < 13) return false;
            w = (int{data[0]} << 24) | (int{data[1]} << 16) | (int{data[2]} << 8) | data[3];
            h = (int{data[4]} << 24) | (int{data[5]} << 16) | (int{data[6]} << 8) | data[7];
            if (data[8] != 8 || data[9] != 6) return false;   // 8-bit RGBA only
            haveIHDR = true;
        } else if (std::strcmp(type, "IDAT") == 0) {
            idat.insert(idat.end(), data, data + len);
        } else if (std::strcmp(type, "IEND") == 0) {
            haveIEND = true;
            break;
        }
        pos += 12 + len;
    }
    if (!haveIHDR || !haveIEND || w <= 0 || h <= 0) return false;

    // Inflate stored deflate blocks (our own writer only).
    if (idat.size() < 2 || idat[0] != 0x78) return false;
    std::vector<uint8_t> raw;
    size_t p = 2;
    bool done = false;
    while (p < idat.size() && !done) {
        const uint8_t b = idat[p++];
        done = (b & 1) != 0;
        const uint8_t type = (b >> 1) & 3;
        if (type != 0) return false;   // only stored blocks are supported
        if (p + 4 > idat.size()) return false;
        const size_t len = idat[p] | (size_t{idat[p + 1]} << 8);
        const size_t nlen = idat[p + 2] | (size_t{idat[p + 3]} << 8);
        p += 4;
        if ((len ^ 0xFFFFu) != nlen || p + len > idat.size()) return false;
        raw.insert(raw.end(), idat.begin() + static_cast<ptrdiff_t>(p),
                   idat.begin() + static_cast<ptrdiff_t>(p + len));
        p += len;
    }

    // Unfilter (filter 0 only) into RGBA pixels.
    const size_t stride = static_cast<size_t>(w) * 4;
    rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    size_t rp = 0;
    for (int y = 0; y < h; ++y) {
        if (rp >= raw.size()) return false;
        if (raw[rp++] != 0) return false;   // only filter 0
        if (rp + stride > raw.size()) return false;
        for (int x = 0; x < w; ++x) {
            const size_t i = rp + static_cast<size_t>(x) * 4;
            rgba[static_cast<size_t>(y) * static_cast<size_t>(w) + x] =
                (uint32_t{raw[i]} << 24) | (uint32_t{raw[i + 1]} << 16) |
                (uint32_t{raw[i + 2]} << 8) | raw[i + 3];
        }
        rp += stride;
    }
    return true;
}

} // namespace png

// ---------------------------------------------------------------------------
// Assertions
// ---------------------------------------------------------------------------
inline std::string goldenPath(const std::string& name) {
    return "tests/visual/golden/" + name + ".png";
}

// Compare the canvas against the stored golden; returns true when it matches
// (or when the golden was just (re)generated via --update).
inline bool expectGolden(const char* name, const RasterCanvas& cv,
                         const char* file, int line) {
    const std::string path = goldenPath(name);
    if (g_updateGoldens) {
        if (!png::writePng(path, cv.width, cv.height, cv.pixels.data())) {
            std::printf("  FAIL %s:%d: could not write golden %s\n", file, line,
                        path.c_str());
            return false;
        }
        std::printf("  [update] wrote golden %s\n", path.c_str());
        return true;
    }
    std::vector<uint32_t> gold;
    int gw = 0, gh = 0;
    if (!png::readPng(path, gw, gh, gold)) {
        std::printf("  FAIL %s:%d: golden %s missing or unreadable "
                    "(run with --update)\n", file, line, path.c_str());
        return false;
    }
    if (gw != cv.width || gh != cv.height) {
        std::printf("  FAIL %s:%d: golden %s size %dx%d != canvas %dx%d\n",
                    file, line, path.c_str(), gw, gh, cv.width, cv.height);
        return false;
    }
    int diff = 0;
    int maxDiff = 0;
    int fx = -1, fy = -1;
    for (int y = 0; y < gh; ++y) {
        for (int x = 0; x < gw; ++x) {
            const uint32_t a = gold[static_cast<size_t>(y) * gw + x];
            const uint32_t b = cv.pixels[static_cast<size_t>(y) * gw + x];
            const int d = std::max(std::max(
                              static_cast<int>((a >> 16) & 0xFF) -
                                  static_cast<int>((b >> 16) & 0xFF),
                              static_cast<int>((a >> 8) & 0xFF) -
                                  static_cast<int>((b >> 8) & 0xFF)),
                          static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF));
            if (d != 0) {
                ++diff;
                maxDiff = std::max(maxDiff, std::abs(d));
                if (fx < 0) { fx = x; fy = y; }
            }
        }
    }
    if (diff != 0) {
        std::printf("  FAIL %s:%d: golden %s differs on %d px (max %d) at %d,%d\n",
                    file, line, name, diff, maxDiff, fx, fy);
        return false;
    }
    std::printf("  ok: golden %s\n", name);
    return true;
}

// Compare a single pixel to an opaque color.
inline bool expectPixel(const RasterCanvas& cv, int x, int y, Color c,
                        const char* file, int line) {
    const uint32_t got = cv.pixelAt(x, y);
    const Color g{static_cast<uint8_t>((got >> 16) & 0xFF),
                  static_cast<uint8_t>((got >> 8) & 0xFF),
                  static_cast<uint8_t>(got & 0xFF), 0xFF};
    if (g.r == c.r && g.g == c.g && g.b == c.b) return true;
    std::printf("  FAIL %s:%d: pixel(%d,%d) got #%02X%02X%02X want #%02X%02X%02X\n",
                file, line, x, y, g.r, g.g, g.b, c.r, c.g, c.b);
    return false;
}

} // namespace visualtest
} // namespace v1
} // namespace miune

#define EXPECT_GOLDEN(name, cv) \
    miune::visualtest::expectGolden(name, (cv), __FILE__, __LINE__)
#define EXPECT_PIXEL(cv, x, y, color) \
    miune::visualtest::expectPixel((cv), (x), (y), (color), __FILE__, __LINE__)
