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
    }
    void endFrame() override {}

    Size measureText(std::string_view text, const Font&) override {
        // Same deterministic metrics as RecordingCanvas (7 px/char, 14 tall),
        // so layout in visual tests matches the headless layout tests.
        return Size{static_cast<int>(text.size()) * 7, 14};
    }

    void pushClip(const Rect& r) override {
        ops.push_back("clip " + std::to_string(r.x) + "," + std::to_string(r.y) +
                      " " + std::to_string(r.w) + "x" + std::to_string(r.h));
        clips_.push_back(r);
    }
    void popClip() override {
        ops.push_back("unclip");
        if (!clips_.empty()) clips_.pop_back();
    }

    uint32_t pixelAt(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return 0;
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + x];
    }

    void fillRect(const Rect& r, Color c) override {
        ops.push_back("fillRect " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " #" + hex(c));
        for (int y = r.y; y < r.bottom(); ++y)
            for (int x = r.x; x < r.right(); ++x) setPixel(x, y, c);
    }

    void fillRoundedRect(const Rect& r, float rad, Color c) override {
        ops.push_back("fillRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad) +
                      " #" + hex(c));
        for (int y = r.y; y < r.bottom(); ++y)
            for (int x = r.x; x < r.right(); ++x)
                if (insideRounded(x, y, r, rad)) setPixel(x, y, c);
    }

    void strokeRoundedRect(const Rect& r, float rad, float strokeWidth, Color c) override {
        ops.push_back("strokeRound " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " r" + std::to_string((int)rad) +
                      " w" + std::to_string((int)strokeWidth) + " #" + hex(c));
        Rect inner{r.x + static_cast<int>(strokeWidth),
                   r.y + static_cast<int>(strokeWidth),
                   r.w - static_cast<int>(2 * strokeWidth),
                   r.h - static_cast<int>(2 * strokeWidth)};
        for (int y = r.y; y < r.bottom(); ++y)
            for (int x = r.x; x < r.right(); ++x)
                if (insideRounded(x, y, r, rad) && !insideRounded(x, y, inner, rad))
                    setPixel(x, y, c);
    }

    void drawText(std::string_view text, const Font&, Color c, int x, int y) override {
        ops.push_back("text[" + std::string(text) + "]@" + std::to_string(x) +
                      "," + std::to_string(y) + " #" + hex(c));
        // Glyph cell is 7x14 (matches measureText); the 5x7 glyph is centered.
        constexpr int kCellW = 7, kCellH = 14, kGlyphH = 7;
        int cx = x;
        for (char ch : text) {
            const uint8_t* rows = fontGlyph(ch);
            if (rows) {
                for (int row = 0; row < kGlyphH; ++row) {
                    for (int col = 0; col < 5; ++col) {
                        if (rows[row] & (1u << col))
                            setPixel(cx + col, y + row + (kCellH - kGlyphH) / 2, c);
                    }
                }
            }
            cx += kCellW;
        }
    }

    void drawImage(const Image& img, const Rect& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) override {
        ops.push_back("image[" + std::to_string(img.width()) + "x" +
                      std::to_string(img.height()) + "]@" +
                      std::to_string(dest.x) + "," + std::to_string(dest.y) +
                      " " + std::to_string(dest.w) + "x" + std::to_string(dest.h) +
                      " rot" + std::to_string((int)rotationDegrees));
        const int iw = img.width(), ih = img.height();
        if (iw <= 0 || ih <= 0 || dest.w <= 0 || dest.h <= 0) return;
        const auto& rgba = img.rgba();
        // Bounding box of the (possibly rotated) quad.
        const float cx = static_cast<float>(dest.x) + dest.w * pivotX;
        const float cy = static_cast<float>(dest.y) + dest.h * pivotY;
        const float ang = rotationDegrees * 3.14159265f / 180.f;
        const float c = std::cos(ang), s = std::sin(ang);
        int minX = dest.x, minY = dest.y, maxX = dest.right(), maxY = dest.bottom();
        if (rotationDegrees != 0.f) {
            // Rotate all four corners around the pivot.
            const float px[4] = {static_cast<float>(dest.x),
                                 static_cast<float>(dest.right()),
                                 static_cast<float>(dest.right()),
                                 static_cast<float>(dest.x)};
            const float py[4] = {static_cast<float>(dest.y),
                                 static_cast<float>(dest.y),
                                 static_cast<float>(dest.bottom()),
                                 static_cast<float>(dest.bottom())};
            minX = maxX = static_cast<int>(px[0]);
            minY = maxY = static_cast<int>(py[0]);
            for (int i = 0; i < 4; ++i) {
                const float dx = px[i] - cx, dy = py[i] - cy;
                const float rx = c * dx - s * dy + cx;
                const float ry = s * dx + c * dy + cy;
                minX = std::min(minX, static_cast<int>(rx));
                minY = std::min(minY, static_cast<int>(ry));
                maxX = std::max(maxX, static_cast<int>(rx) + 1);
                maxY = std::max(maxY, static_cast<int>(ry) + 1);
            }
        }
        for (int y = minY; y < maxY; ++y) {
            for (int x = minX; x < maxX; ++x) {
                // Inverse transform pixel center into the unrotated dest.
                const float fx = x + 0.5f, fy = y + 0.5f;
                float lx = fx, ly = fy;
                if (rotationDegrees != 0.f) {
                    const float dx = fx - cx, dy = fy - cy;
                    lx = c * dx + s * dy + cx;   // inverse rotation
                    ly = -s * dx + c * dy + cy;
                }
                const float u = (lx - dest.x) / static_cast<float>(dest.w);
                const float v = (ly - dest.y) / static_cast<float>(dest.h);
                if (u < 0.f || u >= 1.f || v < 0.f || v >= 1.f) continue;
                // Bilinear sample (matching the GPU's linear filter).
                const float tx = u * iw - 0.5f, ty = v * ih - 0.5f;
                const int ix = static_cast<int>(std::floor(tx));
                const int iy = static_cast<int>(std::floor(ty));
                const float ax = tx - ix, ay = ty - iy;
                const int x0 = std::clamp(ix, 0, iw - 1);
                const int y0 = std::clamp(iy, 0, ih - 1);
                const int x1 = std::clamp(ix + 1, 0, iw - 1);
                const int y1 = std::clamp(iy + 1, 0, ih - 1);
                const auto* p00 = &rgba[(static_cast<size_t>(y0) * iw + x0) * 4];
                const auto* p10 = &rgba[(static_cast<size_t>(y0) * iw + x1) * 4];
                const auto* p01 = &rgba[(static_cast<size_t>(y1) * iw + x0) * 4];
                const auto* p11 = &rgba[(static_cast<size_t>(y1) * iw + x1) * 4];
                Color col;
                auto lerpRow = [&](int ch, const uint8_t* r0, const uint8_t* r1) {
                    const float top = r0[ch] * (1.f - ax) + r1[ch] * ax;
                    return top;
                };
                const float r = lerpRow(0, p00, p10) * (1.f - ay) +
                                lerpRow(0, p01, p11) * ay;
                const float g = lerpRow(1, p00, p10) * (1.f - ay) +
                                lerpRow(1, p01, p11) * ay;
                const float b = lerpRow(2, p00, p10) * (1.f - ay) +
                                lerpRow(2, p01, p11) * ay;
                col.r = static_cast<uint8_t>(r + 0.5f);
                col.g = static_cast<uint8_t>(g + 0.5f);
                col.b = static_cast<uint8_t>(b + 0.5f);
                col.a = 255;   // opaque image; premultiplied = straight
                setPixel(x, y, col);
            }
        }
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
            const float nx = -dy / len * half, ny = dx / len * half;
            // The segment quad (same construction as the Vulkan backend).
            const int x0 = static_cast<int>(std::min(a.x, b.x) - std::fabs(nx)) - 1;
            const int y0 = static_cast<int>(std::min(a.y, b.y) - std::fabs(ny)) - 1;
            const int x1 = static_cast<int>(std::max(a.x, b.x) + std::fabs(nx)) + 2;
            const int y1 = static_cast<int>(std::max(a.y, b.y) + std::fabs(ny)) + 2;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const float fx = x + 0.5f, fy = y + 0.5f;
                    // Signed distance to the segment.
                    const float t = std::clamp(((fx - a.x) * dx + (fy - a.y) * dy) /
                                                   (len * len),
                                               0.f, 1.f);
                    const float px = a.x + t * dx, py = a.y + t * dy;
                    const float ddx = fx - px, ddy = fy - py;
                    if (ddx * ddx + ddy * ddy <= half * half)
                        setPixel(x, y, c);
                }
            }
        }
    }

    void drawPoints(const std::vector<Point>& pts, Color c, float radius) override {
        ops.push_back("points[" + std::to_string(pts.size()) + "] r" +
                      std::to_string((int)radius) + " #" + hex(c));
        const float r2 = radius * radius;
        for (const Point& p : pts) {
            const int x0 = static_cast<int>(p.x - radius) - 1;
            const int y0 = static_cast<int>(p.y - radius) - 1;
            const int x1 = static_cast<int>(p.x + radius) + 2;
            const int y1 = static_cast<int>(p.y + radius) + 2;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const float dx = (x + 0.5f) - p.x, dy = (y + 0.5f) - p.y;
                    if (dx * dx + dy * dy <= r2) setPixel(x, y, c);
                }
            }
        }
    }

    static std::string hex(Color c) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%02X%02X%02X", c.r, c.g, c.b);
        return buf;
    }

private:
    std::vector<Rect> clips_;   // clip stack (pixels outside any clip are dropped)

    bool clipped(int x, int y) const {
        for (const Rect& r : clips_) {
            if (!r.contains(x, y)) return false;
        }
        return true;
    }

    static bool insideRounded(int px, int py, const Rect& r, float rad) {
        const float x = px + 0.5f, y = py + 0.5f;
        if (x < r.x || x >= r.right() || y < r.y || y >= r.bottom()) return false;
        if (rad <= 0.f) return true;
        const float cx = std::clamp(x, static_cast<float>(r.x) + rad,
                                    static_cast<float>(r.right()) - rad);
        const float cy = std::clamp(y, static_cast<float>(r.y) + rad,
                                    static_cast<float>(r.bottom()) - rad);
        const float dx = x - cx;
        const float dy = y - cy;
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
