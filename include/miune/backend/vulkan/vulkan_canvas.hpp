// Miune — Vulkan canvas backend.
//
// A GPU canvas behind the same Canvas interface the Direct2D backend
// implements. Windows only for now: the surface is Win32 and text needs
// DirectWrite. Draws are batched into a single vertex stream and rasterized by two small shaders (rounded-rect SDF + textured
// quads); text is shaped and rasterized by DirectWrite (the same engine as
// the Direct2D backend) into a glyph-atlas texture array.
//
// The renderer keeps its OWN persistent composition image: frames render
// into it with LOAD (so dirty-region repaints preserve the previous frame)
// and a full-window blit presents it to the swapchain. Vulkan swapchain
// images are undefined after acquire, so relying on their content would
// break partial repaints.
//
// This header deliberately hides all Vulkan types behind a pimpl; consumers
// only see the Canvas surface.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <memory>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

class VulkanCanvas : public Canvas {
public:
    VulkanCanvas();
    ~VulkanCanvas() override;

    VulkanCanvas(const VulkanCanvas&) = delete;
    VulkanCanvas& operator=(const VulkanCanvas&) = delete;

    // Create instance/device/swapchain for the given window.
    bool init(HWND hwnd);
    void resize(HWND hwnd);
    bool ok() const;
    // Canvas-interface forms (the opaque native handle).
    bool init(void* hwnd) override { return init(static_cast<HWND>(hwnd)); }
    void resize(void* hwnd) override { resize(static_cast<HWND>(hwnd)); }

    // Read back the composition target (RGBA, physical pixels) — used by the
    // backend's pixel-verification tests, not by applications.
    bool readPixels(std::vector<std::uint8_t>& out, int& w, int& h);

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

private:
    void stroke(const std::vector<Point>& pts, bool ring, Color c, const StrokeStyle& style);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace v1
} // namespace miune
