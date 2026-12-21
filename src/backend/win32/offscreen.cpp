#include "miune/backend/win32/offscreen.hpp"

#include <cstdio>
#include <utility>

#include "miune/core/png.hpp"

namespace miune {
inline namespace v1 {

OffscreenView::OffscreenView(Composer::RootFn root, int width, int height, float scale)
    : m_composer(std::move(root)), m_width(width), m_height(height) {
    m_ok = m_canvas.initOffscreen(width, height, scale);
    m_composer.setErrorHandler([this](const std::string& e) { m_errors.push_back(e); });
    if (m_ok) m_composer.setMeasureCanvas(&m_canvas);
    m_composer.setViewport(width, height);
    frame();
}

bool OffscreenView::frame() {
    m_composer.runPosted();
    m_composer.runEffects(m_timeMs);
    if (!m_composer.update() || !m_ok) return false;
    Rect dirty;
    (void)m_composer.takeDirtyRegion(dirty); // the whole picture is drawn anew
    m_canvas.beginFrame();
    m_canvas.fillRect(Rect{0, 0, m_width, m_height}, Colors::background);
    m_composer.draw(m_canvas);
    m_canvas.endFrame();
    m_ok = m_canvas.ok();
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

Bitmap renderToBitmap(Composer::RootFn root, int width, int height, float scale) {
    OffscreenView view(std::move(root), width, height, scale);
    for (const std::string& e : view.errors()) std::fprintf(stderr, "Miune error: %s\n", e.c_str());
    return view.ok() ? view.picture() : Bitmap{};
}

bool saveScreenshot(Composer::RootFn root, int width, int height, const std::string& path,
                    float scale) {
    std::string error;
    const Bitmap shot = renderToBitmap(std::move(root), width, height, scale);
    if (shot.empty()) error = "Direct2D is not available";
    else if (savePng(shot, path, &error)) return true;
    std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return false;
}

} // namespace v1
} // namespace miune
