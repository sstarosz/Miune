// Miune — DirectWrite text shaping + glyph rasterization for the Vulkan
// backend. See text_engine.hpp.
#include "text_cache.hpp"
#include "text_engine.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <dwrite_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace miune { inline namespace v1 { namespace detail {

using Microsoft::WRL::ComPtr;

namespace {

// Glyph cache key layout (58 bits used):
//   [57..44] face id (14 bits)   [43..28] glyph index (16 bits)
//   [27..2]  em size in 1/64 px (26 bits)   [1..0] subpixel x bucket
constexpr int kSubpixelSteps = 4;

std::uint64_t makeKey(std::uint32_t face, std::uint16_t glyph, float emPx,
                      int bucket) {
    const auto size = static_cast<std::uint64_t>(
        std::clamp(std::lround(emPx * 64.f), 1L, (1L << 26) - 1));
    return (static_cast<std::uint64_t>(face & 0x3FFFu) << 44) |
           (static_cast<std::uint64_t>(glyph) << 28) | (size << 2) |
           static_cast<std::uint64_t>(bucket & 3);
}

std::wstring toWide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(std::max(0, n)), L'\0');
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                            w.data(), n);
    }
    return w;
}

std::uint64_t formatKey(const Font& f) {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    for (char ch : f.family) mix(static_cast<std::uint8_t>(ch));
    mix(static_cast<std::uint32_t>(f.size * 16.f));
    mix(static_cast<std::uint32_t>(f.weight));
    return h;
}

} // namespace

struct TextEngine::Impl {
    ComPtr<IDWriteFactory2> factory;
    float dpiScale = 1.f;
    TextRenderParams params;
    bool systemClearType = false;   // the user's font smoothing is ClearType
    ComPtr<IDWriteRenderingParams> renderingParams;
    std::unordered_map<std::uint64_t, ComPtr<IDWriteTextFormat>> formats;
    // Sizes only: thousands of kept DirectWrite layouts would take much memory.
    TextCache<Size> sizes;
    // Faces seen in glyph runs, by id (the id is part of every glyph key).
    std::vector<ComPtr<IDWriteFontFace>> faces;
    std::unordered_map<IDWriteFontFace*, std::uint32_t> faceIds;

    ComPtr<IDWriteTextFormat> format(const Font& font) {
        const std::uint64_t key = formatKey(font);
        auto it = formats.find(key);
        if (it != formats.end()) return it->second;
        ComPtr<IDWriteTextFormat> f;
        const std::wstring fam = toWide(font.family);
        // Same parameters as D2DCanvas::format — keeps both backends'
        // layouts identical.
        const HRESULT hr = factory->CreateTextFormat(
            fam.c_str(), nullptr,
            static_cast<DWRITE_FONT_WEIGHT>(static_cast<int>(font.weight)),
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, font.size, L"",
            f.GetAddressOf());
        if (FAILED(hr)) return {};
        formats.emplace(key, f);
        return f;
    }

    ComPtr<IDWriteTextLayout> makeLayout(std::string_view text, const Font& font) {
        auto fmt = format(font);
        if (!fmt) return {};
        const std::wstring w = toWide(text);
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(factory->CreateTextLayout(w.c_str(),
                                             static_cast<UINT32>(w.size()),
                                             fmt.Get(), 1e6f, 1e6f,
                                             layout.GetAddressOf()))) {
            return {};
        }
        return layout;
    }

    std::uint32_t faceId(IDWriteFontFace* face) {
        auto it = faceIds.find(face);
        if (it != faceIds.end()) return it->second;
        const auto id = static_cast<std::uint32_t>(faces.size());
        faces.emplace_back(face);   // keeps the face (and its pointer) alive
        faceIds.emplace(face, id);
        return id;
    }
};

namespace {

// Receives the glyph runs of an IDWriteTextLayout and turns each glyph into
// a PlacedGlyph. Pixel snapping stays ENABLED (like Direct2D), so the layout
// hands us pixel-aligned baselines.
class GlyphCollector final : public IDWriteTextRenderer {
public:
    GlyphCollector(TextEngine::Impl& impl, float scale, Point offset,
                   std::vector<PlacedGlyph>& out)
        : impl_(impl), scale_(scale), offset_(offset), out_(out) {}

    // IUnknown (stack object: reference counting is a formality)
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** obj) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *obj = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *obj = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    // IDWritePixelSnapping
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override {
        *m = DWRITE_MATRIX{scale_, 0.f, 0.f, scale_, offset_.x, offset_.y};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* ppd) override {
        *ppd = impl_.dpiScale;
        return S_OK;
    }

    // IDWriteTextRenderer
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baselineX, FLOAT baselineY,
                                           DWRITE_MEASURING_MODE,
                                           const DWRITE_GLYPH_RUN* run,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                           IUnknown*) override {
        if (!run || !run->fontFace || run->glyphCount == 0) return S_OK;
        const float dpi = impl_.dpiScale;
        const std::uint32_t face = impl_.faceId(run->fontFace);
        const float emPx = run->fontEmSize * scale_ * dpi;
        const bool rtl = (run->bidiLevel & 1) != 0;
        float pen = baselineX;   // DIPs
        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            const float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.f;
            const DWRITE_GLYPH_OFFSET off =
                run->glyphOffsets ? run->glyphOffsets[i] : DWRITE_GLYPH_OFFSET{0.f, 0.f};
            const float gx = rtl ? pen - adv - off.advanceOffset : pen + off.advanceOffset;
            const float gy = baselineY - off.ascenderOffset;
            // Integer pixel + one of kSubpixelSteps horizontal phases (each
            // phase is rasterized separately, so glyphs keep DirectWrite's
            // natural, unrounded spacing). The baseline snaps to a pixel.
            const float px = (gx * scale_ + offset_.x) * dpi;
            float ix = std::floor(px);
            int bucket = static_cast<int>(std::lround((px - ix) * kSubpixelSteps));
            if (bucket >= kSubpixelSteps) {
                bucket = 0;
                ix += 1.f;
            }
            PlacedGlyph g;
            g.key = makeKey(face, run->glyphIndices[i], emPx, bucket);
            g.x = static_cast<int>(ix);
            g.y = static_cast<int>(std::lround((gy * scale_ + offset_.y) * dpi));
            out_.push_back(g);
            pen += rtl ? -adv : adv;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT,
                                            const DWRITE_UNDERLINE*, IUnknown*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT,
                                                const DWRITE_STRIKETHROUGH*,
                                                IUnknown*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*,
                                               BOOL, BOOL, IUnknown*) override {
        return S_OK;
    }

private:
    TextEngine::Impl& impl_;
    float scale_;
    Point offset_;
    std::vector<PlacedGlyph>& out_;
};

} // namespace

TextEngine::TextEngine() : impl_(new Impl()) {}
TextEngine::~TextEngine() = default;

bool TextEngine::init() {
    if (impl_->factory) return true;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                                   reinterpret_cast<IUnknown**>(
                                       impl_->factory.GetAddressOf())))) {
        impl_->factory.Reset();
        return false;
    }
    // System text rendering settings (what Direct2D uses by default).
    auto& p = impl_->params;
    if (SUCCEEDED(impl_->factory->CreateRenderingParams(
            impl_->renderingParams.GetAddressOf()))) {
        p.gamma = impl_->renderingParams->GetGamma();
        p.clearTypeContrast = impl_->renderingParams->GetEnhancedContrast();
        ComPtr<IDWriteRenderingParams1> p1;
        p.grayscaleContrast = SUCCEEDED(impl_->renderingParams.As(&p1))
                                  ? p1->GetGrayscaleEnhancedContrast()
                                  : p.clearTypeContrast;
    }
    // Font smoothing: ClearType unless the user turned it off.
    BOOL smoothing = TRUE;
    UINT type = FE_FONTSMOOTHINGCLEARTYPE;
    SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smoothing, 0);
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0);
    impl_->systemClearType = smoothing && type == FE_FONTSMOOTHINGCLEARTYPE;
    return true;
}

bool TextEngine::ok() const { return impl_->factory != nullptr; }

void TextEngine::setDpiScale(float scale) { impl_->dpiScale = std::max(0.25f, scale); }

void TextEngine::setClearTypeAllowed(bool allowed) {
    impl_->params.clearType = allowed && impl_->systemClearType;
}

const TextRenderParams& TextEngine::params() const { return impl_->params; }

Size TextEngine::measure(std::string_view text, const Font& font) {
    if (!ok() || text.empty()) return Size{0, 0};
    return impl_->sizes.at(text, font, [&] {
        auto layout = impl_->makeLayout(text, font);
        if (!layout) return Size{0, 0};
        DWRITE_TEXT_METRICS m{};
        layout->GetMetrics(&m);
        return Size{static_cast<int>(std::ceil(m.widthIncludingTrailingWhitespace)),
                    static_cast<int>(std::ceil(m.height))};
    });
}

bool TextEngine::layout(std::string_view text, const Font& font, Point at, float scale,
                        Point offset, std::vector<PlacedGlyph>& out) {
    if (!ok() || text.empty()) return false;
    auto layout = impl_->makeLayout(text, font);
    if (!layout) return false;
    GlyphCollector collector(*impl_, scale, offset, out);
    return SUCCEEDED(layout->Draw(nullptr, &collector, at.x, at.y));
}

bool TextEngine::rasterize(std::uint64_t key, GlyphBitmap& out) {
    out = GlyphBitmap{};
    if (!ok()) return false;
    const auto faceId = static_cast<std::uint32_t>((key >> 44) & 0x3FFFu);
    if (faceId >= impl_->faces.size()) return false;
    IDWriteFontFace* face = impl_->faces[faceId].Get();
    UINT16 glyph = static_cast<UINT16>((key >> 28) & 0xFFFFu);
    const float emPx = static_cast<float>((key >> 2) & ((1u << 26) - 1)) / 64.f;
    const int bucket = static_cast<int>(key & 3u);

    // Hinting/grid-fitting as DirectWrite recommends for this face and size.
    // Glyph-run analysis cannot do OUTLINE (very large text), so fall back to
    // the symmetric natural mode there.
    DWRITE_RENDERING_MODE mode = DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
    if (FAILED(face->GetRecommendedRenderingMode(emPx, 1.f, DWRITE_MEASURING_MODE_NATURAL,
                                                 impl_->renderingParams.Get(), &mode)) ||
        mode == DWRITE_RENDERING_MODE_OUTLINE || mode == DWRITE_RENDERING_MODE_DEFAULT) {
        mode = DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
    }

    FLOAT advance = 0.f;
    DWRITE_GLYPH_OFFSET offset{0.f, 0.f};
    DWRITE_GLYPH_RUN run{};
    run.fontFace = face;
    run.fontEmSize = emPx;   // physical pixels (no DPI transform below)
    run.glyphCount = 1;
    run.glyphIndices = &glyph;
    run.glyphAdvances = &advance;
    run.glyphOffsets = &offset;

    // ALIASED mode (embedded bitmaps / tiny sizes) only has a 1x1 texture.
    const bool clearType = impl_->params.clearType && mode != DWRITE_RENDERING_MODE_ALIASED;
    const DWRITE_TEXTURE_TYPE texType =
        clearType ? DWRITE_TEXTURE_CLEARTYPE_3x1 : DWRITE_TEXTURE_ALIASED_1x1;

    ComPtr<IDWriteGlyphRunAnalysis> analysis;
    const float originX = static_cast<float>(bucket) / kSubpixelSteps;
    if (FAILED(impl_->factory->CreateGlyphRunAnalysis(
            &run, nullptr, mode, DWRITE_MEASURING_MODE_NATURAL,
            DWRITE_GRID_FIT_MODE_DEFAULT,
            clearType ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE
                      : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
            originX, 0.f, analysis.GetAddressOf()))) {
        return false;
    }
    // Grayscale: the "aliased 1x1" texture holds 8-bit coverage per pixel.
    // ClearType: 3 bytes (R, G, B coverage) per pixel.
    RECT b{};
    if (FAILED(analysis->GetAlphaTextureBounds(texType, &b))) return false;
    out.left = b.left;
    out.top = b.top;
    out.width = std::max(0L, b.right - b.left);
    out.height = std::max(0L, b.bottom - b.top);
    out.clearType = clearType;
    if (out.width == 0 || out.height == 0) {
        out.width = out.height = 0;
        return true;   // valid glyph without ink (space)
    }
    const std::size_t pixels = static_cast<std::size_t>(out.width) * out.height;
    const std::size_t bpp = clearType ? 3 : 1;
    std::vector<std::uint8_t> raw(pixels * bpp);
    if (FAILED(analysis->CreateAlphaTexture(texType, &b, raw.data(),
                                            static_cast<UINT32>(raw.size())))) {
        out = GlyphBitmap{};
        return false;
    }
    // Contrast and gamma are applied when blending (in the shader), exactly
    // like Direct2D does; the atlas stores raw coverage.
    out.rgba.resize(pixels * 4);
    for (std::size_t i = 0; i < pixels; ++i) {
        const std::uint8_t r = raw[i * bpp];
        const std::uint8_t g = raw[i * bpp + (bpp - 1) / 2];
        const std::uint8_t bl = raw[i * bpp + (bpp - 1)];
        out.rgba[i * 4 + 0] = r;
        out.rgba[i * 4 + 1] = g;
        out.rgba[i * 4 + 2] = bl;
        out.rgba[i * 4 + 3] = std::max(r, std::max(g, bl));
    }
    return true;
}

} // namespace detail
} // namespace v1
} // namespace miune
