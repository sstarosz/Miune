// Miune — Vulkan canvas backend.
//
// A GPU canvas behind the same Canvas interface the Direct2D backend
// implements. Draws are batched into a single vertex stream and rasterized by
// two small shaders (rounded-rect SDF + textured quads); text goes through a
// glyph-atlas texture array.
//
// On Windows it draws into a window or offscreen, and DirectWrite (the same
// engine as the Direct2D backend) shapes and rasterizes the text. On Linux it
// draws into a Wayland window or offscreen; text goes through fontconfig,
// HarfBuzz and FreeType, and the default "Segoe UI" stands for the desktop's
// sans-serif font.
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

#include <cstdint>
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

    // Creates instance/device/swapchain for the given window: an HWND, or on
    // Linux a WaylandWindow*. False when that fails. Once the device is lost,
    // ok() is false and this starts again on a new one.
    bool init(void* window) override;
    void resize(void* window) override;
    // Draws into a picture in memory instead of a window: `width` x `height`
    // DIPs, at `scale` pixels a DIP.
    bool initOffscreen(int width, int height, float scale = 1.f);
    // The picture drawn offscreen, as of the last endFrame(); empty for a
    // window canvas.
    Bitmap pixels() const;
    bool ok() const override;

    // Read back the composition target (B8G8R8A8, physical pixels) — used by
    // the backend's pixel-verification tests, not by applications.
    bool readPixels(std::vector<std::uint8_t>& out, int& w, int& h) const;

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
    void startOver();
    void stroke(const std::vector<Point>& pts, bool ring, Color c, const StrokeStyle& style);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace v1
} // namespace miune
