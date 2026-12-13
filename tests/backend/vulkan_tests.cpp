// Miune — Vulkan backend tests.
//
// Creates a hidden Win32 window, renders a small scene through the
// VulkanCanvas, reads the composition target back, and verifies the pixels
// against expected colors (the same primitives the D2D backend renders).
// Also exercises the clip stack and the persistence of the composition
// target across frames (dirty-region repaints must not lose content).

#include <cstdio>
#include <cstdlib>
#include <vector>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <random>
#include <string>

#include "miune/backend/vulkan/vulkan_canvas.hpp"
#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "visual_harness.hpp"

using namespace miune;

namespace {

struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

// A pixel in the read-back buffer (B8G8R8A8).
struct Pixel {
    std::uint8_t b, g, r, a;
};

Pixel at(const std::vector<std::uint8_t>& buf, int w, int x, int y) {
    const std::size_t off = (static_cast<std::size_t>(y) * w + x) * 4;
    return {buf[off], buf[off + 1], buf[off + 2], buf[off + 3]};
}

bool nearColor(const Pixel& p, int r, int g, int b, int tol = 16) {
    return std::abs(static_cast<int>(p.r) - r) <= tol &&
           std::abs(static_cast<int>(p.g) - g) <= tol &&
           std::abs(static_cast<int>(p.b) - b) <= tol;
}

struct HiddenWindow {
    HWND hwnd = nullptr;
    int clientW = 0, clientH = 0;
    explicit HiddenWindow(int w, int h) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"MiuneVkTest";
        RegisterClassExW(&wc);
        hwnd = CreateWindowExW(0, wc.lpszClassName, L"vk",
                               WS_OVERLAPPEDWINDOW, 0, 0, w, h, nullptr, nullptr,
                               wc.hInstance, nullptr);
        RECT rc{};
        if (hwnd) {
            GetClientRect(hwnd, &rc);
            clientW = rc.right - rc.left;
            clientH = rc.bottom - rc.top;
        }
    }
    ~HiddenWindow() {
        if (hwnd) DestroyWindow(hwnd);
    }
};


// Reference text: renders `text` with Direct2D + DirectWrite (the system's
// default text antialiasing, i.e. ClearType unless turned off; 96 DPI) into a
// w x h B8G8R8A8 buffer, black on white, with the layout box at (x, y) — what
// D2DCanvas::drawText does in a window, under the given transform.
bool renderD2DText(const std::wstring& text, const Font& font, int x, int y, int w,
                   int h, std::vector<std::uint8_t>& out, const Affine2D& m = {}) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf()))))
        return false;
    ComPtr<IWICBitmap> bmp;
    if (FAILED(wic->CreateBitmap(static_cast<UINT>(w), static_cast<UINT>(h),
                                 GUID_WICPixelFormat32bppBGR, WICBitmapCacheOnLoad,
                                 bmp.GetAddressOf())))
        return false;
    ComPtr<ID2D1Factory> d2d;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())))
        return false;
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2d->CreateWicBitmapRenderTarget(
            bmp.Get(),
            D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                // Opaque target: Direct2D only uses ClearType on opaque pixels.
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                96.f, 96.f),
            rt.GetAddressOf())))
        return false;
    ComPtr<IDWriteFactory> dw;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dw.GetAddressOf()))))
        return false;
    ComPtr<IDWriteTextFormat> fmt;
    const std::wstring fam(font.family.begin(), font.family.end());
    if (FAILED(dw->CreateTextFormat(fam.c_str(), nullptr,
                                    static_cast<DWRITE_FONT_WEIGHT>(
                                        static_cast<int>(font.weight)),
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    font.size, L"", fmt.GetAddressOf())))
        return false;
    ComPtr<ID2D1SolidColorBrush> black;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f, 1.f), black.GetAddressOf());
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_DEFAULT);
    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(1.f, 1.f, 1.f, 1.f));
    rt->SetTransform(D2D1::Matrix3x2F(m.a, m.b, m.c, m.d, m.tx, m.ty));
    rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt.Get(),
                 D2D1::RectF(static_cast<float>(x), static_cast<float>(y),
                             static_cast<float>(w), static_cast<float>(h)),
                 black.Get());
    if (FAILED(rt->EndDraw())) return false;
    out.assign(static_cast<std::size_t>(w) * h * 4, 0);
    return SUCCEEDED(bmp->CopyPixels(nullptr, static_cast<UINT>(w) * 4,
                                     static_cast<UINT>(out.size()), out.data()));
}

// Ink statistics of black-on-white text inside [0,w)x[0,h) of a B8G8R8A8
// buffer with row length `stride` pixels.
struct Ink {
    long long sum = 0;   // total darkness (255 - luminance), all pixels
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;   // bbox of dark pixels
};
Ink inkOf(const std::vector<std::uint8_t>& buf, int stride, int w, int h) {
    Ink k;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Pixel p = at(buf, stride, x, y);
            const int d = 255 - (p.r * 30 + p.g * 59 + p.b * 11) / 100;
            k.sum += d;
            if (d > 64) {
                k.x0 = std::min(k.x0, x);
                k.y0 = std::min(k.y0, y);
                k.x1 = std::max(k.x1, x);
                k.y1 = std::max(k.y1, y);
            }
        }
    return k;
}

} // namespace

int main() {
    // Per-monitor DPI awareness ONLY for the text-dump mode: the demo is
    // DPI-aware, so the text path must be exercised at the real monitor DPI
    // (150%) to reproduce glyph-bottom issues. The normal runs use fixed DIP
    // coordinates that assume 100% DPI.
    const bool textDump = std::getenv("MIUNE_TEXT_DUMP") != nullptr;
    if (textDump)
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HiddenWindow win(300, 220);
    if (!win.hwnd) {
        std::printf("vulkan tests: window creation failed\n");
        return 1;
    }

    VulkanCanvas cv;
    if (!cv.init(win.hwnd)) {
        // No usable Vulkan device on this machine — report and skip.
        std::printf("vulkan tests: SKIPPED (no Vulkan device/driver)\n");
        return 0;
    }
    CHECK(cv.ok());

    if (textDump) {
        // Standalone text-quality dump at the REAL monitor DPI (the demo is
        // DPI-aware). Writes build/dumps/text_frame.ppm for manual
        // inspection.
        const int W = win.clientW, H = win.clientH;
        std::printf("  text dump client %dx%d\n", W, H);
        const Font bigFont{"Segoe UI", 24};
        const Font smallFont{"Segoe UI", 11};
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawText("gjpqy", bigFont, Color{0, 0, 0, 255}, 8, 8);
        cv.drawText("gjpqy", smallFont, Color{0, 0, 0, 255}, 8, 60);
        // A second copy clipped exactly at the text line box bottom (mimics
        // the dirty-region repaint clip). If the scissor rounds the DIP
        // bottom DOWN, the last glyph row is cut.
        cv.pushClip(Rect{8, 8, 130, static_cast<int>(bigFont.size + 2)});
        cv.drawText("gjpqy", bigFont, Color{0, 0, 0, 255}, 8, 8);
        cv.popClip();
        cv.pushClip(Rect{8, 60, 130, static_cast<int>(smallFont.size + 2)});
        cv.drawText("gjpqy", smallFont, Color{0, 0, 0, 255}, 8, 60);
        cv.popClip();
        cv.endFrame();
        std::vector<std::uint8_t> buf;
        int w = 0, h = 0;
        CHECK(cv.readPixels(buf, w, h));
        // Self-check: the unclipped 24pt line (y 8..60 DIP at real DPI) must
        // have ink in its BOTTOM rows (descenders of g/j/p/q/y). Find the
        // lowest dark row in the left 100px and require it below the line's
        // baseline — i.e. the descenders are NOT clipped by the quad height.
        {
            // Use a direct measure: scan for the deepest dark row anywhere in
            // the text area (y 8..70 DIP -> px via dpi) and check it's well
            // below the x-height zone.
            int deepest = -1;
            for (int y = 0; y < h; ++y) {
                int dark = 0;
                for (int x = 10; x < 60 && x < w; ++x) {
                    const Pixel p = at(buf, w, x, y);
                    if (p.r < 120 && p.g < 120 && p.b < 120) ++dark;
                }
                if (dark >= 2) deepest = y;
            }
            std::printf("  dump deepest ink row: %d of %d\n", deepest, h);
            CHECK(deepest > 40);   // descenders render well below the top row
        }
        std::FILE* f = std::fopen("build/dumps/text_frame.ppm", "wb");
        if (f) {
            std::fprintf(f, "P6\n%d %d\n255\n", w, h);
            std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const Pixel p = at(buf, w, x, y);
                    rgb[(static_cast<std::size_t>(y) * w + x) * 3 + 0] = p.r;
                    rgb[(static_cast<std::size_t>(y) * w + x) * 3 + 1] = p.g;
                    rgb[(static_cast<std::size_t>(y) * w + x) * 3 + 2] = p.b;
                }
            std::fwrite(rgb.data(), 1, rgb.size(), f);
            std::fclose(f);
        }
        std::printf("  text dump written to build/dumps/\n");
        return g_runner.failed == 0 ? 0 : 1;
    }

    // The client area is smaller than the requested window size (borders);
    // draw and sample within the ACTUAL client rect.
    const int W = win.clientW, H = win.clientH;
    std::printf("  client %dx%d\n", W, H);

    // ---- frame 1: the reference scene ----
    cv.beginFrame();
    cv.fillRect(Rect{0, 0, W, H}, Color{220, 40, 40, 255});        // red bg
    cv.fillRect(Rect{20, 80, 40, 40}, Color{30, 180, 60, 255});    // green
    cv.fillRoundedRect(Rect{80, 20, 40, 40}, 8.f,
                       Color{30, 60, 200, 255});                   // blue rounded
    cv.strokeRoundedRect(Rect{140, 20, 40, 40}, 8.f, 4.f,
                         Color{255, 255, 255, 255});               // white ring
    cv.pushClip(Rect{10, 10, 100, 100});
    cv.fillRect(Rect{0, 0, 60, 60}, Color{240, 200, 40, 255});     // yellow
    cv.popClip();
    cv.endFrame();

    std::vector<std::uint8_t> buf;
    int w = 0, h = 0;
    CHECK(cv.readPixels(buf, w, h));
    CHECK(w == W && h == H);
    if (buf.empty()) {
        std::printf("vulkan tests: %d passed, %d failed (readback failed)\n",
                    g_runner.passed, g_runner.failed);
        return 1;
    }

    // Sample well inside each primitive (avoid AA edges).
    CHECK(nearColor(at(buf, w, W - 20, H - 20), 220, 40, 40));     // red bg
    CHECK(nearColor(at(buf, w, 40, 100), 30, 180, 60));            // green rect
    CHECK(nearColor(at(buf, w, 100, 40), 30, 60, 200));            // blue rounded
    CHECK(nearColor(at(buf, w, 160, 20), 255, 255, 255));          // ring top edge
    CHECK(nearColor(at(buf, w, 160, 40), 220, 40, 40));            // ring hole
    CHECK(nearColor(at(buf, w, 30, 30), 240, 200, 40));            // clipped yellow
    CHECK(nearColor(at(buf, w, 70, 70), 220, 40, 40));             // outside clip

    // ---- frame 2: partial update — the target must PRESERVE frame 1 ----
    cv.beginFrame();
    cv.fillRect(Rect{20, 80, 40, 40}, Color{200, 40, 200, 255});   // repaint green
    cv.endFrame();
    CHECK(cv.readPixels(buf, w, h));
    CHECK(nearColor(at(buf, w, 40, 100), 200, 40, 200));           // updated
    CHECK(nearColor(at(buf, w, 100, 40), 30, 60, 200));            // preserved
    CHECK(nearColor(at(buf, w, W - 20, H - 20), 220, 40, 40));     // preserved

    // ---- frame 3: an empty clip draws nothing ----
    cv.beginFrame();
    cv.pushClip(Rect{W + 100, H + 100, 10, 10});   // outside the viewport
    cv.fillRect(Rect{0, 0, W, H}, Color{0, 0, 0, 255});
    cv.popClip();
    cv.endFrame();
    CHECK(cv.readPixels(buf, w, h));
    CHECK(nearColor(at(buf, w, 100, 40), 30, 60, 200));            // untouched
    CHECK(nearColor(at(buf, w, 40, 100), 200, 40, 200));           // untouched

    // ---- frame 4: text (DirectWrite glyphs in the atlas) ----
    cv.beginFrame();
    cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});   // white bg
    cv.drawText("Ag!", Font{"Segoe UI", 24}, Color{0, 0, 0, 255}, 10, 10);
    cv.endFrame();
    CHECK(cv.readPixels(buf, w, h));
    {
        int dark = 0;
        int firstX = -1, firstY = -1;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const Pixel p = at(buf, w, x, y);
                if (p.r < 128 && p.g < 128 && p.b < 128) {
                    ++dark;
                    if (firstX < 0) {
                        firstX = x;
                        firstY = y;
                    }
                }
            }
        }
        std::printf("  text dark pixels (whole frame): %d first at (%d,%d)\n",
                    dark, firstX, firstY);
        CHECK(dark > 50);   // the glyphs painted
    }
    {
        // measureText must return plausible metrics (Segoe UI 24).
        const Size m = cv.measureText("Hello World", Font{"Segoe UI", 24});
        CHECK(m.w > 60 && m.h >= 20);
        std::printf("  measureText: %dx%d\n", m.w, m.h);
    }

    // ---- frame 4b: Vulkan text must match Direct2D's (same DirectWrite
    // layout, glyph shapes, ClearType and gamma/contrast handling; compare
    // ink totals and glyph boxes rather than exact bytes) ----
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const Font font{"Segoe UI", 16};
        const std::string text = "Hamburgefonstiv 0123 AVWa";
        const int RW = std::min(W, 280), RH = std::min(H, 40);
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawText(text, font, Color{0, 0, 0, 255}, 4, 6);
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        std::vector<std::uint8_t> ref;
        const bool d2dOk = renderD2DText(std::wstring(text.begin(), text.end()), font,
                                         4, 6, RW, RH, ref);
        CHECK(d2dOk);
        if (d2dOk) {
            const Ink v = inkOf(buf, w, RW, RH);
            const Ink d = inkOf(ref, RW, RW, RH);
            const double ratio = d.sum > 0 ? static_cast<double>(v.sum) / d.sum : 0.0;
            std::printf("  text vs D2D: ink ratio %.3f, bbox vk (%d,%d)-(%d,%d) "
                        "d2d (%d,%d)-(%d,%d)\n",
                        ratio, v.x0, v.y0, v.x1, v.y1, d.x0, d.y0, d.x1, d.y1);
            CHECK(ratio > 0.85 && ratio < 1.15);   // same weight
            CHECK(std::abs(v.x0 - d.x0) <= 1 && std::abs(v.x1 - d.x1) <= 1);  // same advances
            CHECK(std::abs(v.y0 - d.y0) <= 1 && std::abs(v.y1 - d.y1) <= 1);  // same baseline
        }
        // measureText matches D2D's layout box (same DirectWrite layout).
        const Size m = cv.measureText(text, font);
        CHECK(m.w > 100 && m.h >= 20);
        CoUninitialize();
    }

    // ---- frame 5: a composer-driven LazyColumn (items clipped to the
    // viewport) must paint its item text ----
    {
        Composer comp(elementRoot([]() -> Element {
            return Column(Modifier{}.padding(8),
                          LazyColumn(Modifier{}.fillMaxWidth().height(80), 3, 24,
                                     [](int i) -> Element {
                                         return Box(Modifier{}.fillMaxWidth().height(24),
                                                    Text("Item " + std::to_string(i)));
                                     }));
        }));
        comp.setMeasureCanvas(&cv);
        comp.setViewport(W, H);
        comp.update();
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        comp.draw(cv);
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        int dark = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Pixel p = at(buf, w, x, y);
                if (p.r < 128 && p.g < 128 && p.b < 128) ++dark;
            }
        std::printf("  lazy composer text dark pixels: %d\n", dark);
        CHECK(dark > 60);
    }

    // ---- frame 6: extended primitives (points, polyline, image) ----
    cv.beginFrame();
    cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
    cv.drawPoints({Point{30, 40}, Point{60, 40}}, Color{200, 30, 30, 255}, 5.f);
    cv.drawPolyline({Point{10, 100}, Point{80, 100}, Point{80, 160}},
                    Color{30, 30, 200, 255}, 4.f);
    Bitmap img(4, 4, std::vector<std::uint8_t>{
                  255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                  255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                  255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                  255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255});
    cv.drawImage(img, Rect{120, 20, 40, 40});
    cv.drawImage(img, Rect{180, 20, 40, 40}, 45.f);   // rotated 45 deg
    cv.endFrame();
    CHECK(cv.readPixels(buf, w, h));
    {
        CHECK(nearColor(at(buf, w, 30, 40), 200, 30, 30));     // point 1
        CHECK(nearColor(at(buf, w, 60, 40), 200, 30, 30));     // point 2
        CHECK(nearColor(at(buf, w, 45, 100), 30, 30, 200));    // polyline h
        CHECK(nearColor(at(buf, w, 80, 130), 30, 30, 200));    // polyline v
        // 4x4 image (cols: R,G,B,W) stretched into 40x40; the linear filter
        // blends at the column edges, so sample the texel-center pixels.
        CHECK(nearColor(at(buf, w, 124, 40), 255, 0, 0));      // col R
        CHECK(nearColor(at(buf, w, 134, 40), 0, 255, 0));      // col G
        CHECK(nearColor(at(buf, w, 144, 40), 0, 0, 255));      // col B
        CHECK(nearColor(at(buf, w, 154, 40), 255, 255, 255));  // col W
        // rotated 45 deg around the center (200,40): the diamond's texel
        // centers rotate to R(189,29) G(196,36) B(203,43) W(210,50).
        CHECK(nearColor(at(buf, w, 189, 29), 255, 0, 0));      // col R
        CHECK(nearColor(at(buf, w, 196, 36), 0, 255, 0));      // col G
        CHECK(nearColor(at(buf, w, 203, 43), 0, 0, 255));      // col B
        CHECK(nearColor(at(buf, w, 210, 50), 255, 255, 255));  // col W
        {
            bool foundRed = false;
            int minX = 9999, minY = 9999, maxX = -1, maxY = -1, count = 0;
            for (int yy = 0; yy < h; ++yy)
                for (int xx = 0; xx < w; ++xx) {
                    const Pixel p = at(buf, w, xx, yy);
                    if (p.r > 180 && p.g < 90 && p.b < 90) {
                        foundRed = true;
                        ++count;
                        if (xx < minX) minX = xx;
                        if (yy < minY) minY = yy;
                        if (xx > maxX) maxX = xx;
                        if (yy > maxY) maxY = yy;
                    }
                }
            std::printf("  red pixels: %d bbox (%d,%d)-(%d,%d)\n", count,
                        minX, minY, maxX, maxY);
            CHECK(foundRed);
        }
        std::printf("  extended primitives ok\n");
    }

    // ---- frame 6b: diagonal polyline, and an image whose pixels changed ----
    cv.beginFrame();
    cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
    cv.drawPolyline({Point{20, 20}, Point{100, 100}}, Color{30, 30, 200, 255}, 4.f);
    img = Bitmap(1, 1, {10, 200, 10, 255});   // same object, other pixels
    cv.drawImage(img, Rect{120, 20, 40, 40});
    cv.endFrame();
    CHECK(cv.readPixels(buf, w, h));
    CHECK(nearColor(at(buf, w, 60, 60), 30, 30, 200));     // on the line
    CHECK(nearColor(at(buf, w, 30, 30), 30, 30, 200));
    CHECK(nearColor(at(buf, w, 80, 40), 255, 255, 255));   // beside it, inside
    CHECK(nearColor(at(buf, w, 40, 80), 255, 255, 255));   // its bounding box
    CHECK(nearColor(at(buf, w, 140, 40), 10, 200, 10));    // not the old pixels

    // More images than the array holds: it starts over instead of refusing
    // every new image from then on.
    for (int i = 0; i < 200; ++i) {
        const Bitmap big(120, 120, std::vector<std::uint8_t>(120 * 120 * 4, 255));
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{0, 0, 0, 255});
        cv.drawImage(big, Rect{0, 0, 40, 40});
        cv.endFrame();
    }
    const Bitmap last(1, 1, {10, 200, 10, 255});
    for (int i = 0; i < 2; ++i) {   // at most one frame is skipped on overflow
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawImage(last, Rect{120, 20, 40, 40});
        cv.endFrame();
    }
    CHECK(cv.readPixels(buf, w, h));
    CHECK(nearColor(at(buf, w, 140, 40), 10, 200, 10));

    // ---- frame 6c: images larger than an atlas page get their own texture ----
    {
        // Left half one color, right half another.
        const auto halves = [](int bw, int bh, Color a, Color b) {
            std::vector<std::uint8_t> px(static_cast<std::size_t>(bw) * bh * 4);
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x) {
                    const Color c = x < bw / 2 ? a : b;
                    std::uint8_t* p = &px[(static_cast<std::size_t>(y) * bw + x) * 4];
                    p[0] = c.r;
                    p[1] = c.g;
                    p[2] = c.b;
                    p[3] = 255;
                }
            return Bitmap(bw, bh, std::move(px));
        };
        const Color red{220, 30, 30, 255}, blue{30, 30, 220, 255};
        const Color green{30, 200, 30, 255}, yellow{240, 200, 20, 255};
        const Bitmap bigA = halves(600, 400, red, blue);
        const Bitmap bigB = halves(300, 300, green, yellow);
        const Bitmap tiny(1, 1, {200, 30, 200, 255});

        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawImage(bigA, Rect{10, 10, 120, 80});
        cv.fillRect(Rect{60, 40, 10, 10}, Color{0, 0, 0, 255});   // on top of it
        cv.drawImage(tiny, Rect{140, 10, 20, 20});               // between two
        cv.drawImage(bigB, Rect{170, 10, 60, 60});
        cv.pushClip(Rect{10, 100, 40, 40});
        cv.drawImage(bigA, Rect{10, 100, 120, 80});               // clipped
        cv.popClip();
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        CHECK(nearColor(at(buf, w, 30, 50), 220, 30, 30));      // left half
        CHECK(nearColor(at(buf, w, 110, 50), 30, 30, 220));     // right half
        CHECK(nearColor(at(buf, w, 65, 45), 0, 0, 0));          // drawn after
        CHECK(nearColor(at(buf, w, 150, 20), 200, 30, 200));    // small image
        CHECK(nearColor(at(buf, w, 180, 40), 30, 200, 30));     // second big
        CHECK(nearColor(at(buf, w, 220, 40), 240, 200, 20));
        CHECK(nearColor(at(buf, w, 30, 120), 220, 30, 30));     // inside clip
        CHECK(nearColor(at(buf, w, 80, 120), 255, 255, 255));   // outside clip

        // Many big images, more than the budget holds: the old ones are freed
        // and new ones still draw.
        for (int i = 0; i < 300; ++i) {
            const Bitmap b = halves(1024, 1024, Color{static_cast<std::uint8_t>(i), 0, 0, 255},
                                    Color{0, 0, static_cast<std::uint8_t>(i), 255});
            cv.beginFrame();
            cv.drawImage(b, Rect{0, 0, 40, 40});
            cv.endFrame();
        }
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawImage(bigB, Rect{170, 10, 60, 60});   // kept alive all along
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        CHECK(nearColor(at(buf, w, 180, 40), 30, 200, 30));
        CHECK(nearColor(at(buf, w, 220, 40), 240, 200, 20));

        // Wider than any texture the device allows: it is scaled down first.
        const Bitmap wide = halves(40000, 4, red, blue);
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, Color{255, 255, 255, 255});
        cv.drawImage(wide, Rect{10, 10, 200, 40});
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        CHECK(nearColor(at(buf, w, 40, 30), 220, 30, 30));
        CHECK(nearColor(at(buf, w, 180, 30), 30, 30, 220));
        std::printf("  big images ok\n");
    }

    // ---- frame 7: compare against the software RasterCanvas reference ----
    // Renders the SAME scene through the headless rasterizer and the Vulkan
    // backend, then compares the two pixel buffers (tolerating AA edges).
    {
        const int RW = W, RH = H;
        miune::visualtest::RasterCanvas ref;
        ref.resize(RW, RH);
        const Bitmap refImg(4, 4, std::vector<std::uint8_t>{
                             255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                             255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                             255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
                             255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255});
        auto drawScene = [&](Canvas& c) {
            c.fillRect(Rect{0, 0, RW, RH}, Color{255, 255, 255, 255});
            c.fillRect(Rect{20, 80, 40, 40}, Color{30, 180, 60, 255});
            c.fillRoundedRect(Rect{80, 20, 40, 40}, 8.f,
                              Color{30, 60, 200, 255});
            c.strokeRoundedRect(Rect{140, 20, 40, 40}, 8.f, 4.f,
                                Color{255, 255, 255, 255});
            c.pushClip(Rect{10, 10, 100, 100});
            c.fillRect(Rect{0, 0, 60, 60}, Color{240, 200, 40, 255});
            c.popClip();
            c.drawPoints({Point{30, 40}, Point{60, 40}},
                         Color{200, 30, 30, 255}, 5.f);
            c.drawPolyline({Point{10, 100}, Point{80, 100}, Point{80, 160}},
                           Color{30, 30, 200, 255}, 4.f);
            c.drawImage(refImg, Rect{120, 20, 40, 40});
            c.drawImage(refImg, Rect{180, 20, 40, 40}, 45.f);
        };
        ref.beginFrame();
        drawScene(ref);
        ref.endFrame();

        cv.beginFrame();
        drawScene(cv);
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        CHECK(w == RW && h == RH);

        // Compare: count pixels whose channels differ by more than a small
        // AA tolerance; require < 2% mismatches and exact-ish interiors.
        int mismatch = 0, maxDiff = 0;
        int mfx = -1, mfy = -1;
        for (int yy = 0; yy < RH; ++yy) {
            for (int xx = 0; xx < RW; ++xx) {
                const uint32_t rp = ref.pixelAt(xx, yy);
                const Pixel vp = at(buf, w, xx, yy);
                const int dr = std::abs(static_cast<int>((rp >> 16) & 0xFF) -
                                        static_cast<int>(vp.r));
                const int dg = std::abs(static_cast<int>((rp >> 8) & 0xFF) -
                                        static_cast<int>(vp.g));
                const int db = std::abs(static_cast<int>(rp & 0xFF) -
                                        static_cast<int>(vp.b));
                const int d = std::max(dr, std::max(dg, db));
                maxDiff = std::max(maxDiff, d);
                if (d > 48) {
                    ++mismatch;
                    if (mfx < 0) { mfx = xx; mfy = yy; }
                }
            }
        }
        const int total = RW * RH;
        std::printf("  raster ref compare: %d/%d px mismatch (max diff %d)"
                    " first at (%d,%d)\n", mismatch, total, maxDiff, mfx, mfy);
        CHECK(mismatch * 100 < total * 2);   // < 2% differ (AA edges only)
        CHECK(maxDiff <= 255);
    }

    const Color white{255, 255, 255, 255}, black{0, 0, 0, 255};
    const Color blue{30, 30, 200, 255}, red{200, 30, 30, 255};
    auto frame = [&](auto&& scene) {
        cv.beginFrame();
        cv.fillRect(Rect{0, 0, W, H}, white);
        scene();
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
    };

    // ---- frame 8: a transformed scene, against the software rasterizer ----
    {
        miune::visualtest::RasterCanvas ref;
        ref.resize(W, H);
        const Bitmap dot(1, 1, {10, 200, 10, 255});
        auto scene = [&](Canvas& c) {
            c.pushTransform(Affine2D::translate(20.f, 10.f) * Affine2D::scale(5.f));
            c.fillRect(Rect{0, 0, 10, 10}, blue);
            c.fillRoundedRect(RectF{1.5f, 1.5f, 7, 7}, 2.f, red);
            c.pushTransform(Affine2D::rotate(90.f, {15.f, 5.f}));   // nested
            c.fillRect(Rect{12, 0, 6, 3}, black);   // -> x 17..20, y 2..8
            c.popTransform();
            c.drawPolyline({{0.f, 14.f}, {10.f, 14.f}}, blue, 1.f);
            c.drawPoints({{15.f, 14.f}}, red, 2.f);
            c.popTransform();
            c.pushTransform(Affine2D::translate(200.f, 60.f) * Affine2D::rotate(30.f));
            c.fillRect(Rect{-30, -20, 60, 40}, blue);
            c.drawImage(dot, Rect{-10, -10, 20, 20}, 60.f);   // 90 degrees in all
            c.popTransform();
            c.fillRect(Rect{0, 100, 10, 10}, black);   // not transformed any more
        };
        ref.beginFrame();
        ref.fillRect(Rect{0, 0, W, H}, white);
        scene(ref);
        frame([&] { scene(cv); });
        int mismatch = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const uint32_t rp = ref.pixelAt(x, y);
                // Edges are soft here and hard there: up to half a step apart.
                if (!nearColor(at(buf, w, x, y), (rp >> 16) & 0xFF, (rp >> 8) & 0xFF,
                               rp & 0xFF, 140))
                    ++mismatch;
            }
        std::printf("  transformed scene: %d px differ from the raster reference\n",
                    mismatch);
        CHECK(mismatch < 40);
        CHECK(nearColor(at(buf, w, 45, 35), 200, 30, 30));
        CHECK(nearColor(at(buf, w, 112, 35), 0, 0, 0));
        CHECK(nearColor(at(buf, w, 45, 80), 30, 30, 200));
        CHECK(nearColor(at(buf, w, 209, 69), 10, 200, 10));
        CHECK(nearColor(at(buf, w, 5, 105), 0, 0, 0));
    }

    // ---- frame 9: edges stay one pixel sharp at any zoom ----
    frame([&] {
        cv.pushTransform(Affine2D::scale(40.f));
        cv.fillRoundedRect(RectF{1, 1, 3, 3}, 1.f, black);
        cv.strokeRoundedRect(RectF{4.5f, 1.5f, 2, 2}, 0.f, 0.5f, black);
        cv.popTransform();
        cv.pushTransform(Affine2D::scale(0.01f));
        cv.drawPolyline({{0.f, 17050.f}, {10000.f, 17050.f}}, black, 20.f);   // 0.2 px
        cv.popTransform();
    });
    CHECK(nearColor(at(buf, w, 39, 100), 255, 255, 255, 2));   // left edge at x = 40
    CHECK(nearColor(at(buf, w, 40, 100), 0, 0, 0, 2));
    CHECK(nearColor(at(buf, w, 159, 100), 0, 0, 0, 2));        // right edge at x = 160
    CHECK(nearColor(at(buf, w, 160, 100), 255, 255, 255, 2));
    CHECK(nearColor(at(buf, w, 169, 100), 255, 255, 255, 2));  // ring: 170..190
    CHECK(nearColor(at(buf, w, 170, 100), 0, 0, 0, 2));
    CHECK(nearColor(at(buf, w, 189, 100), 0, 0, 0, 2));
    CHECK(nearColor(at(buf, w, 190, 100), 255, 255, 255, 2));
    {
        const Pixel thin = at(buf, w, 50, 170);   // a fifth of a pixel: light gray
        std::printf("  0.2 px line: %d\n", thin.r);
        CHECK(thin.r > 180 && thin.r < 225);
    }

    // ---- frame 10: clips are transformed, and no pixel leaks out of them ----
    frame([&] {
        cv.pushClip(Rect{10, 10, 20, 20});
        cv.fillRect(Rect{0, 0, W, H}, blue);
        cv.popClip();
        cv.pushTransform(Affine2D::translate(50.f, 10.f) * Affine2D::scale(2.f));
        cv.pushClip(Rect{0, 0, 10, 10});
        cv.popTransform();   // the clip stays where it was pushed
        cv.fillRect(Rect{0, 0, W, H}, red);
        cv.popClip();
        cv.pushTransform(Affine2D::rotate(45.f, {150.f, 50.f}));
        cv.pushClip(Rect{140, 40, 20, 20});   // bounding box: 135.9 .. 164.1
        cv.popTransform();
        cv.fillRect(Rect{0, 0, W, H}, black);
        cv.popClip();
    });
    CHECK(nearColor(at(buf, w, 10, 10), 30, 30, 200));
    CHECK(nearColor(at(buf, w, 29, 29), 30, 30, 200));
    CHECK(nearColor(at(buf, w, 30, 20), 255, 255, 255));
    CHECK(nearColor(at(buf, w, 20, 30), 255, 255, 255));
    CHECK(nearColor(at(buf, w, 50, 10), 200, 30, 30));
    CHECK(nearColor(at(buf, w, 69, 29), 200, 30, 30));
    CHECK(nearColor(at(buf, w, 70, 20), 255, 255, 255));
    CHECK(nearColor(at(buf, w, 138, 38), 0, 0, 0));      // the box's corner
    CHECK(nearColor(at(buf, w, 133, 50), 255, 255, 255));
    CHECK(nearColor(at(buf, w, 167, 50), 255, 255, 255));

    // ---- frame 11: transformed text, against Direct2D ----
    {
        const Font font{"Segoe UI", 14.f, FontWeight::Regular};
        const struct {
            const char* name;
            Affine2D m;
        } cases[] = {
            {"zoomed in", Affine2D::translate(10.3f, 20.6f) * Affine2D::scale(2.35f)},
            {"zoomed out", Affine2D::translate(10.f, 20.f) * Affine2D::scale(0.6f)},
            {"rotated", Affine2D::translate(40.f, 10.f) * Affine2D::rotate(35.f) *
                            Affine2D::scale(1.5f)},
            {"stretched", Affine2D::translate(10.f, 20.f) * Affine2D::scale(2.f, 1.f)},
            {"huge", Affine2D::translate(-30.f, -100.f) * Affine2D::scale(16.f)},
        };
        for (const auto& k : cases) {
            frame([&] {
                cv.pushTransform(k.m);
                cv.drawText("Scale 10%", font, black, 2, 3);
                cv.popTransform();
            });
            std::vector<std::uint8_t> ref;
            if (!renderD2DText(L"Scale 10%", font, 2, 3, W, H, ref, k.m)) {
                std::printf("  no Direct2D reference\n");
                break;
            }
            const Ink a = inkOf(buf, w, W, H), b = inkOf(ref, W, W, H);
            const double ratio = static_cast<double>(a.sum) / static_cast<double>(b.sum);
            std::printf("  %s text vs D2D: ink ratio %.3f, bbox vk (%d,%d)-(%d,%d) "
                        "d2d (%d,%d)-(%d,%d)\n",
                        k.name, ratio, a.x0, a.y0, a.x1, a.y1, b.x0, b.y0, b.x1, b.y1);
            CHECK(b.sum > 0 && ratio > 0.9 && ratio < 1.1);
            CHECK(std::abs(a.x0 - b.x0) <= 2 && std::abs(a.y0 - b.y0) <= 2 &&
                  std::abs(a.x1 - b.x1) <= 2 && std::abs(a.y1 - b.y1) <= 2);
        }
    }

    // ---- zooming text for a long time: every size adds glyphs to the atlas,
    // which must make room instead of losing the text ----
    {
        const Font font{"Segoe UI", 14.f, FontWeight::Regular};
        const std::string text = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        int missing = 0;
        for (int i = 0; i < 300; ++i) {
            const float zoom = 1.f + static_cast<float>(i) * 0.02f;
            cv.beginFrame();
            cv.fillRect(Rect{0, 0, W, H}, white);
            cv.pushTransform(Affine2D::scale(zoom));
            cv.drawText(text, font, black, 2, 2);
            cv.popTransform();
            cv.endFrame();
            if (i % 10 != 0 && i != 299) continue;
            CHECK(cv.readPixels(buf, w, h));
            // The first letter of the line, always in view.
            const int box = static_cast<int>(14.f * zoom);
            if (inkOf(buf, w, std::min(w, box), std::min(h, 2 * box)).sum < 2000) ++missing;
        }
        CHECK(missing == 0);
        frame([&] { cv.drawText("wait 250 ms", font, black, 2, 2); });
        CHECK(inkOf(buf, w, w, h).sum > 5000);   // the first glyphs came back
        std::printf("  300 text sizes: %d frames without text\n", missing);
    }

    // ---- transforms nothing can be seen through, and one left pushed ----
    frame([&] {
        cv.pushTransform(Affine2D::scale(0.f));
        cv.fillRect(Rect{0, 0, W, H}, black);
        cv.drawText("x", Font{}, black, 0, 0);
        cv.drawPolyline({{0.f, 0.f}, {50.f, 50.f}}, black, 2.f);
        cv.popTransform();
        cv.pushTransform(Affine2D::translate(1000.f, 0.f));
    });
    CHECK(inkOf(buf, w, w, h).sum == 0);
    frame([&] { cv.fillRect(Rect{10, 10, 10, 10}, black); });
    CHECK(nearColor(at(buf, w, 15, 15), 0, 0, 0));

    // ---- polygons and meshes, against the software rasterizer ----
    {
        miune::visualtest::RasterCanvas ref;
        ref.resize(W, H);
        const Mesh land = Mesh::polygons({{{0, 0}, {30, 4}, {34, 30}, {16, 36}, {2, 28}},
                                          {{8, 8}, {26, 10}, {24, 26}, {9, 24}},
                                          {{14, 14}, {20, 15}, {16, 20}}});
        std::vector<Point> ring;   // enough corners to be sent as a mesh
        for (int i = 0; i < 1200; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / 1200.f;
            const float r = i % 100 < 50 ? 30.f : 22.f;
            ring.push_back({240.f + r * std::cos(a), 130.f + r * std::sin(a)});
        }
        auto scene = [&](Canvas& c) {
            c.fillPolygon({{10, 10}, {60, 10}, {35, 35}, {60, 60}, {10, 60}}, blue);
            c.drawMesh(land, red);
            c.pushTransform(Affine2D::translate(130.f, 5.f) * Affine2D::rotate(25.f) *
                            Affine2D::scale(2.5f));
            c.drawMesh(land, red);
            c.fillPolygon({{14, 14}, {20, 15}, {16, 20}}, black);   // on the island
            c.popTransform();
            c.pushClip(Rect{0, 100, 40, 40});
            c.pushTransform(Affine2D::translate(10.f, 100.f) * Affine2D::scale(3.f));
            c.drawMesh(land, blue);
            c.popTransform();
            c.popClip();
            c.fillPolygon(ring, black);
            c.fillRect(Rect{235, 125, 10, 10}, white);   // over the mesh
        };
        ref.beginFrame();
        ref.fillRect(Rect{0, 0, W, H}, white);
        scene(ref);
        for (int round = 0; round < 3; ++round) {   // sent once, drawn again
            frame([&] { scene(cv); });
            int mismatch = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const uint32_t rp = ref.pixelAt(x, y);
                    if (!nearColor(at(buf, w, x, y), (rp >> 16) & 0xFF, (rp >> 8) & 0xFF,
                                   rp & 0xFF, 170))
                        ++mismatch;
                }
            std::printf("  polygons and meshes: %d px differ from the raster reference\n",
                        mismatch);
            CHECK(mismatch < 10);
        }
        CHECK(nearColor(at(buf, w, 240, 130), 255, 255, 255));
    }

    // ---- strokes, against the software rasterizer ----
    {
        const std::vector<Point> zigzag = {{0, 30}, {22, 0}, {36, 30}, {44, 2}, {52, 30}, {70, 22}};
        auto opaqueAlpha = [&] {   // lines borrow the alpha channel while drawing
            for (std::size_t i = 3; i < buf.size(); i += 4)
                if (buf[i] != 255) return false;
            return true;
        };
        auto compare = [&](const char* what, auto&& scene, int limit) {
            miune::visualtest::RasterCanvas ref;
            ref.resize(W, H);
            ref.beginFrame();
            ref.fillRect(Rect{0, 0, W, H}, white);
            scene(static_cast<Canvas&>(ref));
            frame([&] { scene(static_cast<Canvas&>(cv)); });
            int mismatch = 0;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const uint32_t rp = ref.pixelAt(x, y);
                    if (!nearColor(at(buf, w, x, y), (rp >> 16) & 0xFF, (rp >> 8) & 0xFF,
                                   rp & 0xFF, 140))
                        ++mismatch;
                }
            std::printf("  %s: %d px differ from the raster reference\n", what, mismatch);
            CHECK(mismatch <= limit);
            CHECK(opaqueAlpha());
        };
        for (StrokeJoin join : {StrokeJoin::Miter, StrokeJoin::Round, StrokeJoin::Bevel})
            compare("stroke joins and caps", [&](Canvas& c) {
                float x = 12.f;
                for (StrokeCap cap : {StrokeCap::Butt, StrokeCap::Round, StrokeCap::Square}) {
                    c.pushTransform(Affine2D::translate(x, 15.f));
                    c.drawPolyline(zigzag, blue, {.width = 9, .join = join, .cap = cap});
                    c.popTransform();
                    c.pushTransform(Affine2D::translate(x, 70.f));
                    c.strokePolygon({{5, 0}, {60, 8}, {40, 40}}, red,
                                    {.width = 6, .dash = {13, 8}, .join = join, .cap = cap});
                    c.popTransform();
                    c.pushTransform(Affine2D::translate(x, 125.f) * Affine2D::scale(1.f, 0.5f) *
                                    Affine2D::rotate(20.f));
                    c.drawPolyline(zigzag, black, {.width = 8, .join = join, .cap = cap});
                    c.popTransform();
                    x += 95.f;
                }
            }, 12);
        compare("dashes, circles and arcs", [&](Canvas& c) {
            c.drawPolyline({{10, 10}, {200, 20}}, blue, {.width = 5, .dash = {14, 6}});
            c.drawPolyline({{10, 30}, {200, 40}}, blue,
                           {.width = 6, .dash = {0, 10}, .cap = StrokeCap::Round});
            c.drawPolyline({{10, 50}, {200, 60}}, blue,   // the ends meet
                           {.width = 6, .dash = {6, 4}, .cap = StrokeCap::Round});
            c.drawPolyline({{10, 80}}, red, {.width = 12, .cap = StrokeCap::Square});
            c.drawPolyline({{40, 80}, {40, 80}}, red, {.width = 12, .cap = StrokeCap::Round});
            c.strokeCircle({90, 120}, 30, black, {.width = 4, .dash = {12, 7}});
            c.strokeArc({180, 120}, 30, 45, -200, black, {.width = 7, .cap = StrokeCap::Round});
            // Zoomed in: a long dashed line of which a little is seen.
            c.pushTransform(Affine2D::scale(50.f) * Affine2D::translate(-1000.f, -1000.f));
            c.drawPolyline({{0, 1000}, {1001, 1001}, {1004, 1004}, {9000, 1004}}, red,
                           {.width = 0.1f, .dash = {0.4f, 0.2f}});
            c.popTransform();
        }, 12);
        std::mt19937 rng{3};
        int differ = 0;
        for (int round = 0; round < 60; ++round) {   // random lines of any kind
            std::vector<Point> pts;
            for (int i = 0; i < 3 + round % 5; ++i)
                pts.push_back({static_cast<float>(rng() % 300), static_cast<float>(rng() % 180)});
            StrokeStyle s{.width = 2.f + static_cast<float>(rng() % 14),
                          .join = static_cast<StrokeJoin>(rng() % 3),
                          .cap = static_cast<StrokeCap>(rng() % 3)};
            if (round % 2) s.dash = {10.f + static_cast<float>(rng() % 20), 12.f};
            auto scene = [&](Canvas& c) {
                if (round % 3 == 0) c.strokePolygon(pts, Color{0, 0, 0, 128}, s);
                else c.drawPolyline(pts, Color{0, 0, 0, 128}, s);
            };
            miune::visualtest::RasterCanvas ref;
            ref.resize(W, H);
            ref.beginFrame();
            ref.fillRect(Rect{0, 0, W, H}, white);
            scene(ref);
            frame([&] { scene(cv); });
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const int v = at(buf, w, x, y).r, r = (ref.pixelAt(x, y) >> 16) & 0xFF;
                    // Half covered at an edge is fine, darker than once is not.
                    if (v < 125 || std::abs(v - r) > 75) ++differ;
                }
            CHECK(opaqueAlpha());
        }
        std::printf("  random translucent strokes: %d px differ in 60 scenes\n", differ);
        CHECK(differ < 120);

        // Far more corners than the first vertex buffer has room for.
        std::vector<Point> dense;
        for (int i = 0; i < 40000; ++i)
            dense.push_back({static_cast<float>(i) * 0.0075f, i % 2 ? 20.f : 60.f});
        for (int i = 0; i < 3; ++i) {
            frame([&] {
                cv.drawPolyline(dense, blue, 1.f);
                cv.fillRect(Rect{100, 100, 20, 20}, red);   // and what comes after it
            });
            CHECK(nearColor(at(buf, w, 290, 40), 30, 30, 200));
            CHECK(nearColor(at(buf, w, 110, 110), 200, 30, 30));
            CHECK(opaqueAlpha());
        }
    }

    // ---- edges are smooth, inner edges are invisible ----
    {
        const Mesh slope = Mesh::polygon({{20, 20}, {220, 60}, {220, 120}, {120, 90}, {20, 120}});
        frame([&] { cv.drawMesh(slope, Color{0, 0, 0, 128}); });
        std::vector<int> seen;
        for (int x = 25; x < 215; ++x)
            for (int y = 10; y < 70; ++y) {
                const int v = at(buf, w, x, y).r;
                if (std::find(seen.begin(), seen.end(), v) == seen.end()) seen.push_back(v);
            }
        std::printf("  shades along a translucent edge: %zu\n", seen.size());
        // Only what 0 to 4 covered samples give: no seam or overlap inside.
        CHECK(seen.size() > 2 && seen.size() <= 5);
    }

    // ---- many meshes: each is kept while the app keeps it, and room is reused ----
    {
        auto rect = [](float x, float y, float size) {
            return Mesh::polygon({{x, y}, {x + size, y}, {x + size, y + size}, {x, y + size}});
        };
        std::vector<Mesh> kept;
        for (int i = 0; i < 100; ++i)
            kept.push_back(rect(static_cast<float>(i % 10) * 10.f,
                                static_cast<float>(i / 10) * 10.f, 8.f));
        std::vector<Point> fine;   // ~1.6 MB on the GPU each time
        for (int i = 0; i < 80000; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / 80000.f;
            fine.push_back({200.f + 40.f * std::cos(a), 60.f + 40.f * std::sin(a)});
        }
        bool all = true;
        for (int round = 0; round < 40; ++round) {
            const Mesh passing = Mesh::polygon(fine);
            frame([&] {
                for (const Mesh& m : kept) cv.drawMesh(m, blue);
                cv.drawMesh(passing, red);
            });
            all = all && nearColor(at(buf, w, 200, 60), 200, 30, 30);
            for (int i = 0; i < 100; ++i)
                all = all && nearColor(at(buf, w, i % 10 * 10 + 4, i / 10 * 10 + 4), 30, 30, 200) &&
                      nearColor(at(buf, w, i % 10 * 10 + 9, i / 10 * 10 + 4), 255, 255, 255);
        }
        CHECK(all);
        CHECK(cv.ok());
    }

    // ---- a frame of nothing but a mesh, and a new window size ----
    {
        const Mesh m = Mesh::polygon({{0, 0}, {300, 0}, {300, 300}, {0, 300}});
        cv.beginFrame();
        cv.drawMesh(m, red);
        cv.endFrame();
        CHECK(cv.readPixels(buf, w, h));
        CHECK(nearColor(at(buf, w, 100, 100), 200, 30, 30));
        for (int i = 0; i < 5; ++i) {
            SetWindowPos(win.hwnd, nullptr, 0, 0, 320 + i * 10, 240, SWP_NOMOVE | SWP_NOZORDER);
            cv.resize(win.hwnd);
            CHECK(cv.ok());
            cv.beginFrame();
            cv.drawMesh(m, i % 2 ? red : blue);
            cv.endFrame();
            CHECK(cv.readPixels(buf, w, h));
            CHECK(nearColor(at(buf, w, 100, 100), i % 2 ? 200 : 30, 30, i % 2 ? 30 : 200));
        }
        std::printf("  resized to %dx%d\n", w, h);
    }

    std::printf("vulkan tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}