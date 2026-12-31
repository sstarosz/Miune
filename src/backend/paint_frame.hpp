// Miune — draws one frame of a composition; every App window uses it.
//
// Internal; not installed, not part of the public API.
#pragma once

#include <cmath>

#include "miune/core/composer.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

// Call after Composer::update(). Draws only what changed and keeps the rest of
// the previous frame, unless everything must be drawn (`full`, as on a new
// canvas) or what changed is not known. `scale` is physical pixels per DIP.
inline void paintFrame(Composer& composer, Canvas& canvas, Size viewport, float scale, bool full) {
    canvas.beginFrame();
    Rect dirty;
    if (composer.takeDirtyRegion(dirty) && !full) {
        // Grown by the half of a 2 DIP line that lies outside of what it goes
        // around, then to whole pixels: a widget that ends within one has drawn
        // on all of it.
        dirty = dirty.outset(1);
        const float x = std::floor(static_cast<float>(dirty.x) * scale);
        const float y = std::floor(static_cast<float>(dirty.y) * scale);
        const RectF damage{x / scale, y / scale,
                           (std::ceil(static_cast<float>(dirty.right()) * scale) - x) / scale,
                           (std::ceil(static_cast<float>(dirty.bottom()) * scale) - y) / scale};
        canvas.pushClip(damage);
        canvas.fillRect(damage, composer.background());
        composer.draw(canvas);
        canvas.popClip();
    } else {
        canvas.fillRect(Rect{0, 0, viewport.w, viewport.h}, composer.background());
        composer.draw(canvas);
    }
    canvas.endFrame();
}

} // namespace detail
} // namespace v1
} // namespace miune
