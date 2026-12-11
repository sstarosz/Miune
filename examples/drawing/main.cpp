// Miune — custom drawing with DrawArea.
//
// DrawPlot draws a grid, a curve and a dot moving along it through a DrawScope.
// The dot can be dragged, the wheel changes the amplitude, a right click starts
// the animation again: pointerInput gets positions in the coordinates DrawPlot
// draws in. Input, slider and animation only write states; reading them in
// onDraw is what makes the plot repaint.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "miune/backend/win32/app.hpp"
#include "miune/miune.hpp"

using namespace miune;

// The curve at x in [0, 1], in [-1, 1].
static float Wave(float x) {
    return std::sin(x * 12.f) * std::cos(x * 3.f);
}

// hover: where the mouse is over the plot (0..1), negative when it is not.
static void DrawPlot(DrawScope& d, float amplitude, float position, float hover) {
    const Theme t = currentTheme();
    const float w = static_cast<float>(d.width());
    const float h = static_cast<float>(d.height());
    auto at = [&](float x) {
        return Point{x * w, h / 2.f - Wave(x) * amplitude * h / 2.f};
    };

    constexpr int kCells = 8;
    for (int i = 1; i < kCells; ++i) {
        d.fillRect({d.width() * i / kCells, 0, 1, d.height()}, t.border);
        d.fillRect({0, d.height() * i / kCells, d.width(), 1}, t.border);
    }

    if (hover >= 0.f) d.fillRect({static_cast<int>(hover * w), 0, 1, d.height()}, t.danger);

    std::vector<Point> curve;
    for (int x = 0; x <= d.width(); x += 2) curve.push_back(at(static_cast<float>(x) / w));
    d.drawPolyline(curve, t.primary, 2.f);

    const Point dot = at(position);
    d.drawPoints({dot}, t.danger, 6.f);
    d.drawText("x = " + std::to_string(static_cast<int>(position * 100.f)) + "%",
               t.caption, t.textSecondary, static_cast<int>(dot.x) + 10,
               static_cast<int>(dot.y) - 8);
}

static Element Plot(State<float> amplitude) {
    auto position = rememberState(0.f);
    auto hover = rememberState(-1.f);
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

    auto onPointer = [amplitude, position, hover, playing](const PointerEvent& e) {
        const float x = std::clamp(e.x / static_cast<float>(e.size.w), 0.f, 1.f);
        const bool left = e.button == PointerButton::Left;
        switch (e.type) {
            case PointerEventType::Press:
            case PointerEventType::Drag:
                if (left) {
                    playing = false;
                    position = x;
                    hover = -1.f;
                }
                break;
            case PointerEventType::Click:
                if (e.button == PointerButton::Right) playing = true;
                break;
            case PointerEventType::Move:
                hover = x;
                break;
            case PointerEventType::Leave:
                hover = -1.f;
                break;
            case PointerEventType::Wheel:
                amplitude = std::clamp(amplitude + e.wheel * 0.05f, 0.f, 1.f);
                break;
            default:
                break;
        }
    };
    return DrawArea(
        Modifier{}.fillMaxWidth().height(380)
                  .background(currentTheme().surface).border(currentTheme().border)
                  .pointerInput(onPointer),
        [amplitude, position, hover](DrawScope& d) {
            DrawPlot(d, amplitude, position, hover);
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
        Text("Amplitude — drag the dot, turn the wheel, right click to play",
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
        Modifier{}.title("Miune — Custom drawing").size(720, 580).backend(backend),
        DrawingApp
    ).run();
}
