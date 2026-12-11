// Miune — custom drawing with DrawArea.
//
// DrawPlot draws an endless grid and curve through a view, an Affine2D that
// maps the plot to the element: dragging moves it, the wheel zooms at the
// mouse. An arrow flies along the curve and can be dragged too; a right click
// lets it fly again, a double click resets the view. Input, slider and
// animation only write states; reading them in onDraw is what makes the plot
// repaint.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "miune/backend/win32/app.hpp"
#include "miune/miune.hpp"

using namespace miune;

// The curve in plot coordinates, where one period of the flight is `size.w` wide.
static Point Curve(float x, Size size, float amplitude) {
    const float t = x / static_cast<float>(size.w);
    const float wave = std::sin(t * 12.f) * std::cos(t * 3.f);
    return {x, static_cast<float>(size.h) / 2.f * (1.f - wave * amplitude)};
}

static void DrawPlot(DrawScope& d, const Affine2D& view, float amplitude, float position) {
    const Theme t = currentTheme();
    const float px = 1.f / view.scaleFactor();   // one DIP on the screen
    const RectF seen = view.inverse().bounds({0, 0, d.width(), d.height()});

    d.pushTransform(view);

    // The grid gets finer when zooming in; its lines stay one DIP wide.
    const float cell = 60.f * std::exp2(std::round(std::log2(px)));
    for (float x = std::ceil(seen.x / cell) * cell; x < seen.right(); x += cell)
        d.fillRect({x - px / 2.f, seen.y, px, seen.h}, t.border);
    for (float y = std::ceil(seen.y / cell) * cell; y < seen.bottom(); y += cell)
        d.fillRect({seen.x, y - px / 2.f, seen.w, px}, t.border);

    std::vector<Point> curve;
    for (float x = seen.x; x <= seen.right() + 2.f * px; x += 2.f * px)
        curve.push_back(Curve(x, d.size(), amplitude));
    d.drawPolyline(curve, t.primary, 2.f * px);

    // The arrow points along the curve and keeps its size on the screen.
    const float x = position * static_cast<float>(d.width());
    const Point at = Curve(x, d.size(), amplitude);
    const Point next = Curve(x + 0.5f, d.size(), amplitude);
    const float heading = std::atan2(next.y - at.y, next.x - at.x) * 180.f / 3.14159265f;
    d.pushTransform(Affine2D::translate(at.x, at.y) * Affine2D::rotate(heading) *
                    Affine2D::scale(px));
    d.drawPolyline({{-9.f, -7.f}, {9.f, 0.f}, {-9.f, 7.f}}, t.danger, 4.f);
    d.popTransform();

    d.popTransform();

    const Point label = view.apply(at);
    d.drawText("x = " + std::to_string(static_cast<int>(position * 100.f)) + "%",
               t.caption, t.textSecondary, label.x + 18.f, label.y - 8.f);
    d.drawText(std::to_string(static_cast<int>(std::round(100.f / px))) + "%", t.caption,
               t.textSecondary, 8, 6);
}

static Element Plot(State<float> amplitude) {
    auto position = rememberState(0.f);
    auto view = rememberState(Affine2D{});
    auto grabbed = rememberState(false);   // the drag moves the arrow, not the view
    auto playing = rememberState(true);
    LaunchedEffect(playing, [position, playing]() -> Effect {
        if (!playing) co_return;
        long long last = co_await withFrameMillis();
        while (true) {
            const long long now = co_await withFrameMillis();
            const float p = position + static_cast<float>(now - last) / 8000.f;
            position = p > 1.f ? 0.f : p;
            last = now;
        }
    });

    auto onPointer = [amplitude, position, view, grabbed, playing](const PointerEvent& e) {
        const Affine2D v = view;
        const float width = static_cast<float>(e.size.w);
        const bool left = e.button == PointerButton::Left;
        switch (e.type) {
            case PointerEventType::Press: {
                const Point arrow = v.apply(Curve(position * width, e.size, amplitude));
                grabbed = left && std::hypot(arrow.x - e.x, arrow.y - e.y) < 16.f;
                if (grabbed) playing = false;
                break;
            }
            case PointerEventType::Drag:
                if (grabbed) {
                    const Point p = v.inverse().apply({e.x, e.y});
                    position = std::clamp(p.x / width, 0.f, 1.f);
                } else if (left) {
                    view = Affine2D::translate(e.dx, e.dy) * v;
                }
                break;
            case PointerEventType::Click:
                if (e.button == PointerButton::Right) playing = true;
                if (left && e.clicks == 2) view = Affine2D{};
                break;
            case PointerEventType::Wheel: {
                const float zoom = v.scaleFactor();
                const float to = std::clamp(zoom * std::pow(1.2f, e.wheel), 0.2f, 50.f);
                view = Affine2D::scale(to / zoom, {e.x, e.y}) * v;
                break;
            }
            default:
                break;
        }
    };
    return DrawArea(
        Modifier{}.fillMaxWidth().height(380)
                  .background(currentTheme().surface).border(currentTheme().border)
                  .pointerInput(onPointer),
        [view, amplitude, position](DrawScope& d) {
            DrawPlot(d, view, amplitude, position);
        });
}

static Element Screen(State<bool> dark) {
    auto amplitude = rememberState(0.8f);
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight()
                  .background(currentTheme().background).padding(24),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Custom drawing", currentTheme().title),
            Spacer(Modifier{}.weight(1)),
            Switch(dark, Modifier{}.clickable([dark] { dark = !dark; }))),
        Spacer(Modifier{}.size(0, 16)),
        Composable(Plot, amplitude),
        Spacer(Modifier{}.size(0, 16)),
        Text("Drag to pan, wheel to zoom, double click to reset", currentTheme().label),
        Spacer(Modifier{}.size(0, 4)),
        Text("Drag the arrow to stop it, right click to let it fly. Amplitude:",
             currentTheme().label),
        Spacer(Modifier{}.size(0, 8)),
        Slider(amplitude, Modifier{}.fillMaxWidth()));
}

static Element DrawingApp() {
    auto dark = rememberState(false);
    return WithTheme(dark ? Theme::Dark() : Theme::Light(), Composable(Screen, dark));
}

int main(int argc, char** argv) {
    // --vulkan runs the Vulkan backend instead of Direct2D.
    Backend backend = Backend::D2D;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--vulkan") == 0) backend = Backend::Vulkan;
    }
    return App(
        Modifier{}.title("Miune — Custom drawing").size(720, 600).backend(backend),
        DrawingApp
    ).run();
}
