// Miune — drawing a composition into a picture in memory, with no window: for
// screenshots in scripts and docs, and for tests that look at what is drawn.
// Text, shapes and images look as they do in a window, with the same fonts.
//
//   Bitmap shot = miune::renderToBitmap(miune::elementRoot(MainScreen), 1280, 800);
//   miune::savePng(shot, "screen.png");
//
// Or step by step, with input, as in a window:
//
//   miune::OffscreenView view(miune::elementRoot(MainScreen), 1280, 800);
//   view.click(40, 20);          // opens a dropdown, say
//   view.frame();
//   miune::savePng(view.picture(), "open.png");
#pragma once

#include <string>
#include <vector>

#include "miune/backend/win32/d2d_canvas.hpp"
#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"

namespace miune {
inline namespace v1 {

// A composition drawn into a picture of `width` x `height` DIPs, at `scale`
// pixels a DIP. Like a window it runs frames and takes input; unlike one it is
// never on screen, and nothing moves on its own: frame() and advance() run
// the next frame.
//
// The first frame is run by the constructor.
class OffscreenView {
public:
    OffscreenView(Composer::RootFn root, int width, int height, float scale = 1.f);
    OffscreenView(const OffscreenView&) = delete;
    OffscreenView& operator=(const OffscreenView&) = delete;

    // False when Direct2D, DirectWrite or WIC is not there; nothing is drawn then.
    bool ok() const { return m_ok; }

    // Runs posted work and due effects, recomposes, and draws the whole
    // picture. Returns false when nothing changed.
    bool frame();
    // One frame, `ms` later: for effects that wait with delay().
    bool advance(long long ms);

    // A left click at a point, in DIPs. Call frame() after it to see what it
    // changed.
    void click(int x, int y);

    // The picture of the last frame: width * scale x height * scale pixels.
    Bitmap picture() const { return m_canvas.pixels(); }

    // What the Composer reported, such as a section that threw.
    const std::vector<std::string>& errors() const { return m_errors; }

    // For other input (keys, the wheel, moves) and the tree.
    Composer& composer() { return m_composer; }

private:
    D2DCanvas m_canvas; // before m_composer, which measures with it
    std::vector<std::string> m_errors;
    Composer m_composer;
    int m_width;
    int m_height;
    long long m_timeMs = 0;
    bool m_ok = false;
};

// The first frame of a composition as a picture; empty when it cannot be
// drawn. Errors the composition reports go to stderr.
Bitmap renderToBitmap(Composer::RootFn root, int width, int height, float scale = 1.f);

// renderToBitmap, saved as a PNG file. False when it cannot be drawn or saved;
// the reason goes to stderr.
bool saveScreenshot(Composer::RootFn root, int width, int height, const std::string& path,
                    float scale = 1.f);

} // namespace v1
} // namespace miune
