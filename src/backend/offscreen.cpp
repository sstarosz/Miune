#include "miune/backend/offscreen.hpp"

#include <cstdio>
#include <utility>

#ifdef _WIN32
#include "miune/backend/win32/d2d_canvas.hpp"
#else
#include "miune/backend/vulkan/vulkan_canvas.hpp"
#endif
#include "miune/core/png.hpp"
#include "paint_frame.hpp"

namespace miune {
inline namespace v1 {

struct OffscreenView::Target {
#ifdef _WIN32
    D2DCanvas canvas;
#else
    VulkanCanvas canvas;
#endif
};

OffscreenView::OffscreenView(Composer::RootFn root, int width, int height, float scale,
                             WindowTheme theme)
    : m_target(std::make_unique<Target>()), m_composer(std::move(root)), m_width(width),
      m_height(height), m_scale(scale) {
    m_ok = m_target->canvas.initOffscreen(width, height, scale);
    m_composer.setErrorHandler([this](const std::string& e) { m_errors.push_back(e); });
    m_composer.windowTheme() = std::move(theme);
    if (m_ok) m_composer.setMeasureCanvas(&m_target->canvas);
    m_composer.setViewport(width, height);
    frame();
}

OffscreenView::~OffscreenView() = default;

Bitmap OffscreenView::picture() const {
    return m_target->canvas.pixels();
}

bool OffscreenView::frame() {
    m_composer.runPosted();
    m_composer.runCoroutines(m_timeMs);
    if (!m_composer.update() || !m_ok) return false;
    detail::paintFrame(m_composer, m_target->canvas, {m_width, m_height}, m_scale, !m_drawn);
    m_drawn = true;
    m_ok = m_target->canvas.ok();
    return true;
}

bool OffscreenView::advance(long long ms) {
    m_timeMs += ms;
    return frame();
}

void OffscreenView::click(int x, int y) {
    m_composer.handleMouseMove(x, y);
    m_composer.handleMouseDown(x, y);
    m_composer.handleMouseUp(x, y);
}

Bitmap renderToBitmap(Composer::RootFn root, int width, int height, float scale,
                      WindowTheme theme) {
    OffscreenView view(std::move(root), width, height, scale, std::move(theme));
    for (const std::string& e : view.errors()) std::fprintf(stderr, "Miune error: %s\n", e.c_str());
    return view.ok() ? view.picture() : Bitmap{};
}

bool saveScreenshot(Composer::RootFn root, int width, int height, const std::string& path,
                    float scale, WindowTheme theme) {
    std::string error;
    const Bitmap shot = renderToBitmap(std::move(root), width, height, scale, std::move(theme));
    if (shot.empty()) error = "no canvas is available to draw with";
    else if (savePng(shot, path, &error)) return true;
    std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return false;
}

} // namespace v1
} // namespace miune
