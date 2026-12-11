// Miune — DirectWrite text shaping + glyph rasterization for the Vulkan
// backend (Windows).
//
// The Vulkan canvas used to rasterize glyphs itself (stb_truetype), which
// never quite matched the Direct2D backend: no hinting, different weights,
// different advances. This helper uses the SAME engine Direct2D uses:
//   - layout:  IDWriteTextLayout with the same text format parameters as
//              D2DCanvas, so measureText() and glyph positions are identical
//              between the two backends;
//   - raster:  IDWriteGlyphRunAnalysis (ClearType when the system uses it
//              and the GPU can blend it, grayscale otherwise; the font's
//              recommended hinting/grid-fit mode), one glyph at a time, at
//              4 horizontal subpixel offsets, cached by the caller.
//   - blend:   params() reports the system gamma and contrast so the shader
//              can apply DirectWrite's own contrast/gamma correction.
//
// Internal to the Vulkan backend; not installed, not part of the public API.
#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 { namespace detail {

// One glyph placed by DWriteText::layout, in PHYSICAL pixels.
struct PlacedGlyph {
    std::uint64_t key = 0;   // glyph cache key (face, glyph, size, subpixel x)
    int x = 0;               // integer pixel x of the glyph's baseline origin
    int y = 0;               // integer pixel y of the baseline
};

// Coverage of one glyph, 4 bytes per pixel (R, G, B coverage + max in A;
// R = G = B for grayscale glyphs). left/top place the bitmap relative to the
// baseline origin (top is negative for ink above the baseline).
struct GlyphBitmap {
    int left = 0;
    int top = 0;
    int width = 0;    // 0 = no ink (e.g. a space)
    int height = 0;
    bool clearType = false;   // per-channel coverage
    std::vector<std::uint8_t> rgba;
};

// System text rendering settings, as Direct2D would use them.
struct TextRenderParams {
    float gamma = 1.8f;
    float grayscaleContrast = 1.f;   // enhanced contrast for grayscale text
    float clearTypeContrast = 1.f;   // enhanced contrast for ClearType text
    bool clearType = false;          // glyphs are rasterized as ClearType
};

class DWriteText {
public:
    DWriteText();
    ~DWriteText();
    DWriteText(const DWriteText&) = delete;
    DWriteText& operator=(const DWriteText&) = delete;

    // Creates the DirectWrite factory. Returns false if DirectWrite is
    // unavailable (then nothing else does anything).
    bool init();
    bool ok() const;

    // Physical pixels per DIP (monitor DPI / 96).
    void setDpiScale(float scale);

    // ClearType needs per-channel (dual-source) blending; the canvas allows
    // it only when the GPU supports that. Call before drawing any text.
    void setClearTypeAllowed(bool allowed);
    const TextRenderParams& params() const;

    // Layout box of a single line in DIPs, computed exactly like
    // D2DCanvas::measureText (ceil of width incl. trailing whitespace, ceil
    // of line height).
    Size measure(std::string_view text, const Font& font);

    // Lays the text out with its layout box at `at` (DIPs), like
    // D2DCanvas::drawText, scales the result and moves it by `offset` DIPs, and
    // appends one PlacedGlyph per glyph, rasterized at the scaled size.
    bool layout(std::string_view text, const Font& font, Point at, float scale,
                Point offset, std::vector<PlacedGlyph>& out);

    // Rasterizes the glyph a PlacedGlyph key refers to.
    bool rasterize(std::uint64_t key, GlyphBitmap& out);

    struct Impl;   // defined in dwrite_text.cpp

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace detail
} // namespace v1
} // namespace miune
