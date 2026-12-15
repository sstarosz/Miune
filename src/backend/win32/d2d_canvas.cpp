#include "miune/backend/win32/d2d_canvas.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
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

inline D2D1_RECT_F d2dRect(const RectF& r) {
    return D2D1::RectF(r.x, r.y, r.right(), r.bottom());
}
} // namespace

D2DCanvas::~D2DCanvas() {
    // The COM objects go before COM does.
    rt_.Reset();
    hwndRt_.Reset();
    dc_.Reset();
    picture_.Reset();
    brushes_.clear();
    formats_.clear();
    bitmaps_.clear();
    meshes_.clear();
    for (auto& joins : strokeStyles_)
        for (auto& style : joins) style.Reset();
    dw_.Reset();
    d2d_.Reset();
    if (comStarted_) CoUninitialize();
}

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
        hwndRt_.ReleaseAndGetAddressOf());
    rt_ = hwndRt_;
    if (SUCCEEDED(hr) && rt_) {
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        rt_.As(&dc_);   // no harm when it fails: see drawMesh
        return true;
    }
    rt_.Reset();
    hwndRt_.Reset();
    return false;
}

bool D2DCanvas::initOffscreen(int width, int height, float scale) {
    if (width <= 0 || height <= 0 || !(scale > 0.f)) return false;
    // WIC is COM. A thread that runs COM in another mode keeps it.
    if (!comStarted_) comStarted_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                   d2d_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(dw_.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) return false;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(wic.GetAddressOf()));
    if (FAILED(hr)) return false;
    const auto px = [scale](int dips) {
        return static_cast<UINT>(std::max(1.f, std::ceil(static_cast<float>(dips) * scale)));
    };
    hr = wic->CreateBitmap(px(width), px(height), GUID_WICPixelFormat32bppPBGRA,
                           WICBitmapCacheOnLoad, picture_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;
    const float dpi = 96.f * scale;
    hr = d2d_->CreateWicBitmapRenderTarget(
        picture_.Get(),
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi,
            dpi),
        rt_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !rt_) {
        rt_.Reset();
        return false;
    }
    hwnd_ = nullptr;
    hwndRt_.Reset();
    rt_.As(&dc_);
    return true;
}

Bitmap D2DCanvas::pixels() const {
    if (!picture_) return {};
    UINT w = 0, h = 0;
    if (FAILED(picture_->GetSize(&w, &h))) return {};
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    if (FAILED(picture_->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba.size()),
                                    rgba.data())))
        return {};
    // Premultiplied BGRA -> straight RGBA.
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        const std::uint8_t b = rgba[i], g = rgba[i + 1], r = rgba[i + 2], a = rgba[i + 3];
        const auto straight = [a](std::uint8_t c) {
            return a == 0 ? std::uint8_t{0}
                          : static_cast<std::uint8_t>(std::min(255, (c * 255 + a / 2) / a));
        };
        rgba[i] = straight(r);
        rgba[i + 1] = straight(g);
        rgba[i + 2] = straight(b);
    }
    return Bitmap(static_cast<int>(w), static_cast<int>(h), std::move(rgba));
}

void D2DCanvas::resize(HWND hwnd) {
    hwnd_ = hwnd;
    if (!hwndRt_) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float dpi = static_cast<float>(GetDpiForWindow(hwnd));
    hwndRt_->SetDpi(dpi, dpi);   // the window may have moved to another monitor
    hwndRt_->Resize(D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
                            static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top))));
}

void D2DCanvas::beginFrame() {
    if (rt_) rt_->BeginDraw();
    resetTransform();
}

void D2DCanvas::endFrame() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET || FAILED(hr)) {
        // Device lost: drop resources; the window recreates on next frame.
        rt_.Reset();
        hwndRt_.Reset();
        dc_.Reset();
        brushes_.clear();
        bitmaps_.clear();
        formats_.clear();
        meshes_.clear();
    }
    std::erase_if(meshes_, [](const auto& e) { return e.second.lifetime.expired(); });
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

void D2DCanvas::transformChanged() {
    if (!rt_) return;
    const Affine2D& m = transform();
    rt_->SetTransform(D2D1::Matrix3x2F(m.a, m.b, m.c, m.d, m.tx, m.ty));
}

void D2DCanvas::pushClip(const RectF& r) {
    // Under a transform, Direct2D clips to the bounding box as well.
    if (rt_) rt_->PushAxisAlignedClip(d2dRect(r), D2D1_ANTIALIAS_MODE_ALIASED);
}

void D2DCanvas::popClip() {
    if (rt_) rt_->PopAxisAlignedClip();
}

void D2DCanvas::fillRect(const RectF& r, Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    rt_->FillRectangle(d2dRect(r), br.Get());
}

void D2DCanvas::fillRoundedRect(const RectF& r, float radius, Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(d2dRect(r), radius, radius);
    rt_->FillRoundedRectangle(rr, br.Get());
}

void D2DCanvas::strokeRoundedRect(const RectF& r, float radius, float strokeWidth,
                                  Color c) {
    if (!rt_) return;
    auto br = brush(c);
    if (!br) return;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(d2dRect(r), radius, radius);
    rt_->DrawRoundedRectangle(rr, br.Get(), strokeWidth);
}

void D2DCanvas::drawText(std::string_view text, const Font& font, Color c, Point at) {
    if (!rt_ || !dw_) return;
    auto fmt = format(font);
    auto br = brush(c);
    if (!fmt || !br) return;
    const std::wstring w = toWide(text);
    if (w.empty()) return;
    const Size m = measureText(text, font);
    rt_->DrawText(w.c_str(), static_cast<UINT32>(w.size()), fmt.Get(),
                  d2dRect({at.x, at.y, m.w, m.h}), br.Get());
}

// ---- extended primitives ---------------------------------------------------

void D2DCanvas::drawImage(const Bitmap& img, const RectF& dest,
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

    const float px = dest.x + dest.w * pivotX;
    const float py = dest.y + dest.h * pivotY;
    D2D1_MATRIX_3X2_F old{};
    rt_->GetTransform(&old);
    D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Translation(-px, -py) *
                          D2D1::Matrix3x2F::Rotation(rotationDegrees) *
                          D2D1::Matrix3x2F::Translation(px, py);
    rt_->SetTransform(m * old);
    rt_->DrawBitmap(bmp, d2dRect(dest), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    rt_->SetTransform(old);
}

ID2D1StrokeStyle* D2DCanvas::strokeStyle(StrokeJoin join, StrokeCap cap) {
    auto& style = strokeStyles_[static_cast<std::size_t>(join)][static_cast<std::size_t>(cap)];
    if (!style) {
        const D2D1_CAP_STYLE end = cap == StrokeCap::Round    ? D2D1_CAP_STYLE_ROUND
                                   : cap == StrokeCap::Square ? D2D1_CAP_STYLE_SQUARE
                                                              : D2D1_CAP_STYLE_FLAT;
        const D2D1_LINE_JOIN corner = join == StrokeJoin::Round   ? D2D1_LINE_JOIN_ROUND
                                      : join == StrokeJoin::Bevel ? D2D1_LINE_JOIN_BEVEL
                                                                  : D2D1_LINE_JOIN_MITER_OR_BEVEL;
        d2d_->CreateStrokeStyle(D2D1::StrokeStyleProperties(end, end, end, corner, kMiterLimit),
                                nullptr, 0, style.GetAddressOf());
    }
    return style.Get();
}

void D2DCanvas::stroke(const std::vector<Point>& pts, bool ring, Color c,
                       const StrokeStyle& style) {
    const float scale = transform().scaleFactor();
    if (!rt_ || !(style.width > 0.f) || !(scale > 0.f) || !std::isfinite(scale)) return;
    auto br = brush(c);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (!br || FAILED(d2d_->CreatePathGeometry(geo.GetAddressOf())) ||
        FAILED(geo->Open(sink.GetAddressOf())))
        return;
    float dpi = 96.f, dpiY = 96.f;
    rt_->GetDpi(&dpi, &dpiY);
    const float pixel = 96.f / dpi / scale;
    const D2D1_SIZE_F size = rt_->GetSize();
    const RectF seen = transform().inverse().bounds({0, 0, size.width, size.height});
    const float reach = style.width * kMiterLimit;
    bool any = false;
    // One path for all dashes: where they overlap, the color shows once.
    detail::strokeRuns(
        pts, ring, style, pixel,
        {seen.x - reach, seen.y - reach, seen.w + 2.f * reach, seen.h + 2.f * reach},
        [&](const std::vector<Point>& run, bool closed) {
            const auto* p = reinterpret_cast<const D2D1_POINT_2F*>(run.data());
            if (run.size() == 1) {
                const float half = style.width / 2.f;
                if (style.cap == StrokeCap::Round)
                    rt_->FillEllipse(D2D1::Ellipse(p[0], half, half), br.Get());
                if (style.cap == StrokeCap::Square)
                    rt_->FillRectangle({p->x - half, p->y - half, p->x + half, p->y + half},
                                       br.Get());
                return;
            }
            sink->BeginFigure(p[0], D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLines(p + 1, static_cast<UINT32>(run.size() - 1));
            sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
            any = true;
        });
    if (SUCCEEDED(sink->Close()) && any)
        rt_->DrawGeometry(geo.Get(), br.Get(), style.width, strokeStyle(style.join, style.cap));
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

Microsoft::WRL::ComPtr<ID2D1PathGeometry> D2DCanvas::path(
    const std::vector<std::vector<Point>>& rings, D2D1_FILL_MODE mode) {
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(d2d_->CreatePathGeometry(geo.GetAddressOf())) ||
        FAILED(geo->Open(sink.GetAddressOf())))
        return {};
    static_assert(sizeof(Point) == sizeof(D2D1_POINT_2F) &&
                  offsetof(Point, y) == offsetof(D2D1_POINT_2F, y));
    sink->SetFillMode(mode);
    for (const auto& ring : rings) {
        if (ring.size() < 3) continue;
        const auto* pts = reinterpret_cast<const D2D1_POINT_2F*>(ring.data());
        sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLines(pts + 1, static_cast<UINT32>(ring.size() - 1));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    if (FAILED(sink->Close())) return {};
    return geo;
}

void D2DCanvas::fillPolygon(const std::vector<Point>& pts, Color c) {
    if (!rt_ || pts.size() < 3) return;
    auto br = brush(c);
    auto geo = path({pts}, D2D1_FILL_MODE_ALTERNATE);
    if (br && geo) rt_->FillGeometry(geo.Get(), br.Get());
}

void D2DCanvas::drawMesh(const Mesh& mesh, Color c) {
    if (!rt_ || mesh.empty()) return;
    auto br = brush(c);
    if (!br) return;
    auto it = meshes_.find(mesh.id());
    if (it == meshes_.end()) {
        // Direct2D's own meshes have hard edges, so the filled area becomes a
        // path. Its realization keeps the path's triangles on the GPU; there
        // are no curves, so one made at any size is exact at every other.
        CachedMesh m{mesh.lifetime(), path(mesh.outline(), D2D1_FILL_MODE_WINDING), {}};
        if (dc_ && m.path)
            dc_->CreateFilledGeometryRealization(m.path.Get(), 1.f, m.realization.GetAddressOf());
        it = meshes_.emplace(mesh.id(), std::move(m)).first;
    }
    const CachedMesh& m = it->second;
    if (m.realization) {
        dc_->DrawGeometryRealization(m.realization.Get(), br.Get());
    } else if (m.path) {
        rt_->FillGeometry(m.path.Get(), br.Get());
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
