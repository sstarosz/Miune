// Miune — Direct2D + DirectWrite canvas (GPU-accelerated Win32 backend).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// windows.h defines a DrawText macro (UNICODE builds) that would mangle the
// ID2D1RenderTarget::DrawText declaration in d2d1.h; the GDI function is not
// used here, so drop the macro before including Direct2D.
#ifdef DrawText
#undef DrawText
#endif

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#include <d2d1.h>
#include <d2d1_2.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

// Hardware-accelerated 2D canvas using Direct2D for shapes and DirectWrite
// for text. Draws in logical DIPs; brushes and text formats are cached so
// frames do not re-create resources.
//
// It draws into a window (init(HWND)) or into a picture in memory
// (initOffscreen), which pixels() reads back; see also OffscreenView.
class D2DCanvas : public Canvas {
public:
    D2DCanvas() = default;
    ~D2DCanvas() override;

    D2DCanvas(const D2DCanvas&) = delete;
    D2DCanvas& operator=(const D2DCanvas&) = delete;

    // Create factories + render target for the given window.
    bool init(HWND hwnd);
    void resize(HWND hwnd);
    // Draws into a picture in memory instead of a window: `width` x `height`
    // DIPs, at `scale` pixels a DIP (1 is 96 DPI). Text, shapes and images look
    // as they do in a window at that scale.
    bool initOffscreen(int width, int height, float scale = 1.f);
    // The picture drawn offscreen, as of the last endFrame(); empty for a
    // window canvas.
    Bitmap pixels() const;
    // Canvas-interface forms (the opaque native handle).
    bool init(void* hwnd) override { return init(static_cast<HWND>(hwnd)); }
    void resize(void* hwnd) override { resize(static_cast<HWND>(hwnd)); }
    bool ok() const override { return rt_ != nullptr; }

    // ---- Canvas ----
    void beginFrame() override;
    void endFrame() override;
    Size measureText(std::string_view text, const Font& font) override;
    void pushClip(const Rect& r) override { pushClip(RectF(r)); }
    void pushClip(const RectF& r) override;
    void popClip() override;
    void fillRect(const Rect& r, Color c) override { fillRect(RectF(r), c); }
    void fillRect(const RectF& r, Color c) override;
    void fillRoundedRect(const Rect& r, float radius, Color c) override {
        fillRoundedRect(RectF(r), radius, c);
    }
    void fillRoundedRect(const RectF& r, float radius, Color c) override;
    void strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) override {
        strokeRoundedRect(RectF(r), radius, strokeWidth, c);
    }
    void strokeRoundedRect(const RectF& r, float radius, float strokeWidth, Color c) override;
    void drawText(std::string_view text, const Font& font, Color c, int x, int y) override {
        drawText(text, font, c, Point{static_cast<float>(x), static_cast<float>(y)});
    }
    void drawText(std::string_view text, const Font& font, Color c, Point at) override;
    void drawImage(const Bitmap& img, const Rect& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) override {
        drawImage(img, RectF(dest), rotationDegrees, pivotX, pivotY);
    }
    void drawImage(const Bitmap& img, const RectF& dest, float rotationDegrees = 0.f,
                   float pivotX = 0.5f, float pivotY = 0.5f) override;
    void drawPolyline(const std::vector<Point>& pts, Color c, float width) override {
        stroke(pts, false, c, {.width = width});
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, const StrokeStyle& s) override {
        stroke(pts, false, c, s);
    }
    void strokePolygon(const std::vector<Point>& pts, Color c, const StrokeStyle& s) override {
        stroke(pts, true, c, s);
    }
    void drawPoints(const std::vector<Point>& pts, Color c, float radius) override;
    void fillPolygon(const std::vector<Point>& pts, Color c) override;
    void drawMesh(const Mesh& mesh, Color c) override;

protected:
    void transformChanged() override;

private:
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dw_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> hwndRt_;   // rt_, of a window
    Microsoft::WRL::ComPtr<IWICBitmap> picture_;             // rt_ draws here, offscreen
    bool comStarted_ = false;   // initOffscreen started COM, so ~D2DCanvas ends it
    HWND hwnd_ = nullptr;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>> brushes_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats_;
    // GPU copies of drawn images by Bitmap::contentId(); dropped when an image
    // has not been drawn for a while.
    struct CachedBitmap {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        uint64_t lastFrame = 0;
    };
    std::unordered_map<uint64_t, CachedBitmap> bitmaps_;
    uint64_t frame_ = 0;
    // Drawn meshes by Mesh::id(), for as long as the app keeps them. The
    // realization is the shape on the GPU, ready to draw at any transform.
    struct CachedMesh {
        std::weak_ptr<const void> lifetime;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        Microsoft::WRL::ComPtr<ID2D1GeometryRealization> realization;   // may be missing
    };
    std::unordered_map<uint64_t, CachedMesh> meshes_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext1> dc_;   // rt_, when Windows offers it

    // By StrokeJoin and StrokeCap.
    std::array<std::array<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>, 3>, 3> strokeStyles_;

    bool createTarget();
    void stroke(const std::vector<Point>& pts, bool ring, Color c, const StrokeStyle& style);
    ID2D1StrokeStyle* strokeStyle(StrokeJoin join, StrokeCap cap);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path(const std::vector<std::vector<Point>>& rings,
                                                   D2D1_FILL_MODE mode);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush(Color c);
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format(const Font& font);
    std::wstring toWide(std::string_view s) const;
    static uint64_t fontKey(const Font& f);
    static D2D1_COLOR_F toD2D(Color c);
};

} // namespace v1
} // namespace miune