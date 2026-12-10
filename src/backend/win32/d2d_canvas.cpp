#include "miune/backend/win32/d2d_canvas.hpp"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>

// windows.h defines a DrawText macro that would collide with
// ID2D1RenderTarget::DrawText; the GDI function is not used here.
#ifdef DrawText
#undef DrawText
#endif

namespace miune { inline namespace v1 {

namespace {
constexpr uint64_t kBitmapKeepFrames = 120;   // unused bitmaps live this long

inline float fclamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
} // namespace

bool D2DCanvas::init(HWND hwnd) {
    hwnd_ = hwnd;
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                   d2d_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(dw_.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) return false;
    return createTarget();
}

bool D2DCanvas::createTarget() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT32 w = static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left));
    const UINT32 h = static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top));
    const UINT dpi = GetDpiForWindow(hwnd_);
    HRESULT hr = d2d_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
        D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE),
        rt_.GetAddressOf());
    if (SUCCEEDED(hr) && rt_) {
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        return true;
    }
    rt_.Reset();
    return false;
}

void D2DCanvas::resize(HWND hwnd) {
    hwnd_ = hwnd;
    if (!rt_) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float dpi = static_cast<float>(GetDpiForWindow(hwnd));
    rt_->SetDpi(dpi, dpi);   // the window may have moved to another monitor
    rt_->Resize(D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
                            static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top))));
}

void D2DCanvas::beginFrame() {
    if (rt_) rt_->BeginDraw();
}

void D2DCanvas::endFrame() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET || FAILED(hr)) {
        // Device lost: drop resources; the window recreates on next frame.
        rt_.Reset();
        brushes_.clear();
        bitmaps_.clear();
        formats_.clear();
    }
    ++frame_;
    for (auto it = bitmaps_.begin(); it != bitmaps_.end();) {
        it = frame_ - it->second.lastFrame > kBitmapKeepFrames ? bitmaps_.erase(it)
                                                               : std::next(it);
    }
}

Size D2DCanvas::measureText(std::string_view text, const Font& font) {
    if (!dw_) return Size{0, 0};
    auto fmt = format(font);
    if (!fmt) return Size{0, 0};
    const std::wstring w = toWide(text);
    if (w.empty()) return Size{0, 0};
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    HRESULT hr = dw_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()),
                                       fmt.Get(), 1e6f, 1e6f, layout.GetAddressOf());
    if (FAILED(hr)) return Size{0, 0};
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    // width EXCLUDES trailing whitespace; the field's caret and layout must
    // count it (a trailing space the user just typed still has advance
    // width), so use widthIncludingTrailingWhitespace. height is the line
    // height (an empty string reports the font's line height too).
    return Size{static_cast<int>(std::ceil(m.widthIncludingTrailingWhitespace)),
                static_cast<int>(std::ceil(m.height))};
}

void D2DCanvas::pushClip(const Rect& r) {
    if (!rt_) return;
    rt_->PushAxisAlignedClip(
        D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y),
                    static_cast<float>(r.right()), static_cast<float>(r.bottom())),
        D2D1_ANTIALIAS_MODE_ALIASED);
}

void D2DCanvas::popClip() {
    if (rt_) rt_->PopAxisAlignedClip();
}

void D2DCanvas::fillRect(const Rect& r, Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    rt_->FillRectangle(D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y),
                                   static_cast<float>(r.right()), static_cast<float>(r.bottom())),
                       br.Get());
}

void D2DCanvas::fillRoundedRect(const Rect& r, float radius, Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y),
                    static_cast<float>(r.right()), static_cast<float>(r.bottom())),
        radius, radius);
    rt_->FillRoundedRectangle(rr, br.Get());
}

void D2DCanvas::strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y),
                    static_cast<float>(r.right()), static_cast<float>(r.bottom())),
        radius, radius);
    rt_->DrawRoundedRectangle(rr, br.Get(), strokeWidth);
}

void D2DCanvas::drawText(std::string_view text, const Font& font, Color c, int x, int y) {
    if (!rt_ || !dw_) return;
    auto fmt = format(font);
    auto br = brush(c);
    if (!fmt || !br) return;
    const std::wstring w = toWide(text);
    if (w.empty()) return;
    const Size m = measureText(text, font);
    const D2D1_RECT_F rect = D2D1::RectF(static_cast<float>(x), static_cast<float>(y),
                                         static_cast<float>(x + m.w), static_cast<float>(y + m.h));
    rt_->DrawText(w.c_str(), static_cast<UINT32>(w.size()), fmt.Get(), rect, br.Get());
}

// ---- extended primitives ---------------------------------------------------

void D2DCanvas::drawImage(const Image& img, const Rect& dest,
                          float rotationDegrees, float pivotX, float pivotY) {
    if (!rt_ || img.empty()) return;
    ID2D1Bitmap* bmp = nullptr;
    auto it = bitmaps_.find(img.contentId());
    if (it != bitmaps_.end()) {
        it->second.lastFrame = frame_;
        bmp = it->second.bitmap.Get();
    } else {
        // Convert straight RGBA -> premultiplied BGRA (D2D's format).
        std::vector<std::uint8_t> premul(static_cast<std::size_t>(img.width()) *
                                         img.height() * 4);
        const auto& rgba = img.rgba();
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            const float a = rgba[i + 3] / 255.f;
            premul[i] = static_cast<std::uint8_t>(rgba[i + 2] * a + 0.5f);
            premul[i + 1] = static_cast<std::uint8_t>(rgba[i + 1] * a + 0.5f);
            premul[i + 2] = static_cast<std::uint8_t>(rgba[i] * a + 0.5f);
            premul[i + 3] = rgba[i + 3];
        }
        Microsoft::WRL::ComPtr<ID2D1Bitmap> b;
        if (SUCCEEDED(rt_->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(img.width()),
                            static_cast<UINT32>(img.height())),
                premul.data(), static_cast<UINT32>(img.width()) * 4,
                D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                         D2D1_ALPHA_MODE_PREMULTIPLIED)),
                b.GetAddressOf()))) {
            bitmaps_.emplace(img.contentId(), CachedBitmap{b, frame_});
            bmp = b.Get();
        }
    }
    if (!bmp) return;

    const float px = static_cast<float>(dest.x) + dest.w * pivotX;
    const float py = static_cast<float>(dest.y) + dest.h * pivotY;
    D2D1_MATRIX_3X2_F old{};
    rt_->GetTransform(&old);
    D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Translation(-px, -py) *
                          D2D1::Matrix3x2F::Rotation(rotationDegrees) *
                          D2D1::Matrix3x2F::Translation(px, py);
    rt_->SetTransform(m * old);
    rt_->DrawBitmap(bmp,
                    D2D1::RectF(static_cast<float>(dest.x), static_cast<float>(dest.y),
                                static_cast<float>(dest.right()),
                                static_cast<float>(dest.bottom())),
                    1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    rt_->SetTransform(old);
}

void D2DCanvas::drawPolyline(const std::vector<Point>& pts, Color c, float width) {
    if (!rt_ || pts.size() < 2) return;
    auto br = brush(c);
    if (!br) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    if (FAILED(d2d_->CreatePathGeometry(geo.GetAddressOf()))) return;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(sink.GetAddressOf()))) return;
    sink->BeginFigure(D2D1::Point2F(pts[0].x, pts[0].y),
                      D2D1_FIGURE_BEGIN_HOLLOW);
    for (std::size_t i = 1; i < pts.size(); ++i) {
        sink->AddLine(D2D1::Point2F(pts[i].x, pts[i].y));
    }
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    rt_->DrawGeometry(geo.Get(), br.Get(), width);
}

void D2DCanvas::drawPoints(const std::vector<Point>& pts, Color c, float radius) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    for (const Point& p : pts) {
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), radius, radius),
                         br.Get());
    }
}

// ---- resource caching ------------------------------------------------------

Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> D2DCanvas::brush(Color c) {
    const uint32_t key = c.toARGB();
    auto it = brushes_.find(key);
    if (it != brushes_.end()) return it->second;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> b;
    if (SUCCEEDED(rt_->CreateSolidColorBrush(toD2D(c), b.GetAddressOf()))) {
        brushes_.emplace(key, b);
    }
    return b;
}

uint64_t D2DCanvas::fontKey(const Font& f) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    for (char ch : f.family) mix(static_cast<uint8_t>(ch));
    mix(static_cast<uint32_t>(f.size * 16.f));
    mix(static_cast<uint32_t>(f.weight));
    return h;
}

Microsoft::WRL::ComPtr<IDWriteTextFormat> D2DCanvas::format(const Font& font) {
    if (!dw_) return {};
    const uint64_t key = fontKey(font);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> f;
    const std::wstring fam = toWide(font.family);
    HRESULT hr = dw_->CreateTextFormat(
        fam.c_str(), nullptr,
        static_cast<DWRITE_FONT_WEIGHT>(static_cast<int>(font.weight)),
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        font.size, L"", f.GetAddressOf());
    if (SUCCEEDED(hr)) formats_.emplace(key, f);
    return f;
}

std::wstring D2DCanvas::toWide(std::string_view s) const {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                        nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), len);
    return out;
}

D2D1_COLOR_F D2DCanvas::toD2D(Color c) {
    return D2D1::ColorF(static_cast<float>(c.r) / 255.f,
                        static_cast<float>(c.g) / 255.f,
                        static_cast<float>(c.b) / 255.f,
                        static_cast<float>(c.a) / 255.f);
}

} // namespace v1
} // namespace miune
