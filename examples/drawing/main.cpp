// Miune — custom drawing with DrawArea.
//
// DrawPlot draws an endless grid and curve through a view, an Affine2D that
// maps the plot to the element: dragging moves it, the wheel zooms at the
// mouse. An arrow flies along the curve and can be dragged too; a right click
// lets it fly again, a double click resets the view. Input, slider and
// animation only write states; reading them in onDraw is what makes the plot
// repaint.
//
// The island is a Mesh of some 20000 triangles. It is built once and stays on
// the GPU, so moving and zooming it costs next to nothing.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

// The curve in plot coordinates, where one period of the flight is `size.w` wide.
static Point Curve(float x, Size size, float amplitude) {
    const float t = x / static_cast<float>(size.w);
    const float wave = std::sin(t * 12.f) * std::cos(t * 3.f);
    return {x, static_cast<float>(size.h) / 2.f * (1.f - wave * amplitude)};
}

// A ring around `at` with a rugged line, like a coast.
static std::vector<Point> Coast(Point at, float radius, int points, float seed) {
    std::vector<Point> ring;
    for (int i = 0; i < points; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(points);
        float r = 1.f;
        for (int k = 0, waves = 3; waves < points / 4; ++k, waves = waves * 2 + 1)
            r += 0.22f * std::pow(0.6f, static_cast<float>(k)) *
                 std::sin(a * static_cast<float>(waves) + seed * static_cast<float>(k + 1));
        ring.push_back({at.x + radius * r * std::cos(a), at.y + radius * r * std::sin(a)});
    }
    return ring;
}

// Land with two lakes, and an island in one of them.
static Mesh Island() {
    return Mesh::polygons({Coast({330, 190}, 130.f, 20000, 1.7f),
                           Coast({290, 170}, 40.f, 1000, 4.f),
                           Coast({290, 170}, 10.f, 200, 2.f),
                           Coast({390, 230}, 22.f, 500, 5.f)});
}

static void DrawPlot(DrawScope& d, const Affine2D& view, const Mesh& island, float amplitude,
                     float position) {
    const Theme t = currentTheme();
    const float px = 1.f / view.scaleFactor();   // one DIP on the screen
    const RectF seen = view.inverse().bounds({0, 0, d.width(), d.height()});

    d.pushTransform(view);

    d.drawMesh(island, t.success.withAlpha(70));

    // The grid gets finer when zooming in; its lines stay one DIP wide.
    const float cell = 60.f * std::exp2(std::round(std::log2(px)));
    for (float x = std::ceil(seen.x / cell) * cell; x < seen.right(); x += cell)
        d.fillRect({x - px / 2.f, seen.y, px, seen.h}, t.border);
    for (float y = std::ceil(seen.y / cell) * cell; y < seen.bottom(); y += cell)
        d.fillRect({seen.x, y - px / 2.f, seen.w, px}, t.border);

    // The curve is solid up to the arrow, and dashed where it is yet to fly.
    const float x = position * static_cast<float>(d.width());
    const Point at = Curve(x, d.size(), amplitude);
    const auto curve = [&](float from, float to) {
        std::vector<Point> line;
        for (float cx = from; cx < to; cx += 2.f * px) line.push_back(Curve(cx, d.size(), amplitude));
        line.push_back(Curve(to, d.size(), amplitude));
        return line;
    };
    const float left = std::min(seen.x, x), right = std::max(seen.right(), x);
    d.drawPolyline(curve(left, x), t.primary, 2.f * px);
    d.drawPolyline(curve(x, right), t.primary,
                   {.width = 2.f * px, .dash = {8.f * px, 5.f * px}});

    // Around the arrow, how far it has come; the rest of the way is dotted.
    const float done = 360.f * position;
    d.strokeArc(at, 26.f * px, -90.f, done, t.danger,
                {.width = 3.f * px, .cap = StrokeCap::Round});
    d.strokeArc(at, 26.f * px, -90.f + done, 360.f - done, t.danger,
                {.width = 2.f * px, .dash = {0.f, 6.f * px}, .cap = StrokeCap::Round});

    // The arrow points along the curve and keeps its size on the screen.
    const Point next = Curve(x + 0.5f, d.size(), amplitude);
    const float heading = std::atan2(next.y - at.y, next.x - at.x) * 180.f / 3.14159265f;
    d.pushTransform(Affine2D::translate(at.x, at.y) * Affine2D::rotate(heading) *
                    Affine2D::scale(px));
    d.fillPolygon({{-10.f, -8.f}, {12.f, 0.f}, {-10.f, 8.f}, {-5.f, 0.f}}, t.danger);
    d.popTransform();

    d.popTransform();

    const Point label = view.apply(at);
    d.drawText("x = " + std::to_string(static_cast<int>(position * 100.f)) + "%",
               t.captionFont, t.textSecondary, label.x + 34.f, label.y - 8.f);
    d.drawText(std::to_string(static_cast<int>(std::round(100.f / px))) + "%", t.captionFont,
               t.textSecondary, 8, 6);
}

// Moves the arrow along the curve while playing.
static SectionCoroutine MoveArrow(bool playing, State<float> position) {
    if (!playing) co_return;
    long long last = co_await withFrameMillis();
    while (true) {
        const long long now = co_await withFrameMillis();
        const float p = position + static_cast<float>(now - last) / 8000.f;
        position = p > 1.f ? 0.f : p;
        last = now;
    }
}

static Element Plot(State<float> amplitude) {
    const auto island = keepResultOf(Island);
    auto position = watch(0.f);
    auto view = watch(Affine2D{});
    auto grabbed = watch(false);   // the drag moves the arrow, not the view
    auto holding = watch(false);   // the left button is held on the plot
    auto playing = watch(true);
    startSectionCoroutine(MoveArrow, playing, position);

    auto onPointer = [amplitude, position, view, grabbed, holding,
                      playing](const PointerEvent& e) {
        const Affine2D v = view;
        const float width = static_cast<float>(e.size.w);
        const bool left = e.button == PointerButton::Left;
        switch (e.type) {
            case PointerEventType::Press: {
                const Point arrow = v.apply(Curve(position * width, e.size, amplitude));
                grabbed = left && std::hypot(arrow.x - e.x, arrow.y - e.y) < 16.f;
                if (grabbed) playing = false;
                if (left) holding = true;
                break;
            }
            case PointerEventType::Release:
                if (left) holding = false;
                break;
            case PointerEventType::Cancel:
                holding = false;
                break;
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
                  .cursor(holding ? Cursor::Grabbing : Cursor::Grab)
                  .pointerInput(onPointer),
        [view, island, amplitude, position](DrawScope& d) {
            DrawPlot(d, view, island.value(), amplitude, position);
        });
}

static Element Screen(State<bool> dark) {
    auto amplitude = watch(0.8f);
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight()
                  .background(currentTheme().background).padding(24),
        Row(
            Modifier{}.fillMaxWidth(),
            Title("Custom drawing"),
            Spacer(Modifier{}.weight(1)),
            Switch(dark, Modifier{}.clickable([dark] { dark = !dark; }))),
        Spacer(Modifier{}.size(0, 16)),
        Section(Plot, amplitude),
        Spacer(Modifier{}.size(0, 16)),
        Text("Drag to pan, wheel to zoom, double click to reset",
             {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 4)),
        Text("Drag the arrow to stop it, right click to let it fly. Amplitude:",
             {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 8)),
        Slider(amplitude, Modifier{}.fillMaxWidth()));
}

static Element DrawingApp() {
    auto dark = watch(false);
    return WithTheme(dark ? Theme::Dark() : Theme::Light(), Section(Screen, dark));
}

int main(int argc, char** argv) {
    // --direct2d draws with Direct2D instead of Vulkan.
    Backend backend = Backend::Vulkan;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--direct2d") == 0) backend = Backend::D2D;
        // --screenshot FILE draws the first frame into a PNG file, with no window.
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            return saveScreenshot(elementRoot(DrawingApp), 720, 600, argv[i + 1]) ? 0 : 1;
    }
    return App(
        Modifier{}.title("Miune — Custom drawing").size(720, 600).backend(backend),
        DrawingApp
    ).run();
}
