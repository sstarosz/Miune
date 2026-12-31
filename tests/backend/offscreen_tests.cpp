// Miune — tests for drawing into a picture with no window (OffscreenView,
// renderToBitmap): real drawing and text, no window.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "miune/backend/offscreen.hpp"
#ifdef _WIN32
#include "miune/backend/win32/d2d_canvas.hpp"
#else
#include "miune/backend/vulkan/vulkan_canvas.hpp"
#endif
#include "miune/miune.hpp"
#include "paint_frame.hpp"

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

constexpr Color red{220, 30, 40};

struct Pixel {
    int r, g, b, a;
};
Pixel at(const Bitmap& b, int x, int y) {
    const auto& p = b.rgba();
    const std::size_t i = (static_cast<std::size_t>(y) * b.width() + x) * 4;
    return {p[i], p[i + 1], p[i + 2], p[i + 3]};
}
bool isRed(Pixel p) {
    return p.r == red.r && p.g == red.g && p.b == red.b && p.a == 255;
}
// Pixels in a rectangle much darker than the background: ink of text.
int dark(const Bitmap& b, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (const Pixel p = at(b, x, y); p.r + p.g + p.b < 3 * 128) ++n;
    return n;
}

// A red square of 40, "Hello" under it at y 40, a dropdown under that at y 70.
Element Screen(State<int> choice) {
    return Column(Box(Modifier{}.size(40, 40).background(red)),
                  Box(Modifier{}.height(30), Text("Hello")),
                  Dropdown(choice, {"alpha", "beta"}, Modifier{}.width(160)));
}

void test_picture() {
    const State<int> choice = State(-1);
    OffscreenView view(elementRoot([choice] { return Screen(choice); }), 300, 200);
    CHECK(view.ok());
    CHECK(view.errors().empty());
    const Bitmap p = view.picture();
    CHECK(p.width() == 300 && p.height() == 200);
    if (p.width() != 300 || p.height() != 200) return;
    CHECK(isRed(at(p, 0, 0)) && isRed(at(p, 39, 39)));
    CHECK(!isRed(at(p, 40, 20)) && !isRed(at(p, 20, 40)));
    CHECK(at(p, 250, 20).a == 255);        // the background is opaque
    CHECK(dark(p, 0, 40, 80, 70) > 20);    // "Hello" left ink
    CHECK(dark(p, 0, 110, 160, 200) == 0); // nothing below the dropdown yet
    std::printf("ok: a picture with shapes and text\n");
}

// Real fonts: the ink of a wrapped text stays in its column, on several lines,
// and what follows is below the last one.
void test_text_wraps() {
    constexpr int kColumn = 120;
    constexpr int kWidth = 400;
    constexpr int kHeight = 200;
    const std::string sentence = "The ship keeps its heading until the next waypoint is reached.";
    const auto lineBelow = [](const Bitmap& p) {   // the row of the red line under the text
        for (int y = 0; y < p.height(); ++y) {
            if (isRed(at(p, 0, y))) {
                return y;
            }
        }
        return -1;
    };
    const auto draw = [&](TextOptions options) {
        return renderToBitmap(elementRoot([&] {
                                  return Column(Modifier{}.width(kColumn),
                                                Text(sentence, options),
                                                Box(Modifier{}.size(kColumn, 4).background(red)));
                              }),
                              kWidth, kHeight);
    };
    const int one = lineBelow(draw({.maxLines = 1}));
    const int two = lineBelow(draw({.maxLines = 2}));
    const Bitmap all = draw({});
    const int whole = lineBelow(all);
    CHECK(one > 8 && std::abs(two - 2 * one) <= 1);
    CHECK(whole > two);
    CHECK(dark(all, 0, whole - one, kColumn, whole) > 10);      // ink on the last line
    CHECK(dark(all, kColumn, 0, kWidth, kHeight) == 0);         // none beside the column
    CHECK(dark(all, 0, whole + 4, kWidth, kHeight) == 0);       // none below the line
    for (const int lines : {1, 2}) {
        const Bitmap cut = draw({.maxLines = lines});
        CHECK(dark(cut, 0, 0, kColumn, one * lines) > 10);
        CHECK(dark(cut, kColumn, 0, kWidth, kHeight) == 0);
    }
    std::printf("ok: a text wraps, or is cut, inside of its column\n");
}

void test_popup_and_frames() {
    const State<int> choice = State(-1);
    OffscreenView view(elementRoot([choice] { return Screen(choice); }), 300, 200);
    CHECK(!view.frame()); // nothing changed
    view.click(80, 85);   // opens the dropdown
    CHECK(view.frame());
    const Bitmap p = view.picture();
    CHECK(dark(p, 0, 110, 160, 200) > 20); // its list is drawn too
    std::printf("ok: input, frames and popups\n");
}

void test_scale() {
    const State<int> choice = State(-1);
    const Bitmap p =
        renderToBitmap(elementRoot([choice] { return Screen(choice); }), 300, 200, 2.f);
    CHECK(p.width() == 600 && p.height() == 400);
    if (p.width() != 600) return;
    CHECK(isRed(at(p, 79, 79)) && !isRed(at(p, 81, 20)));
    std::printf("ok: twice the pixels at scale 2\n");
}

void test_save() {
    const State<int> choice = State(-1);
    const Bitmap p = renderToBitmap(elementRoot([choice] { return Screen(choice); }), 120, 80);
    const auto back = decodePng(encodePng(p));
    CHECK(back && back->rgba() == p.rgba());
    std::printf("ok: a picture as a PNG\n");
}

// A window's picture: each frame draws only what changed, unless `full`.
struct WindowPicture {
#ifdef _WIN32
    D2DCanvas canvas;
#else
    VulkanCanvas canvas;
#endif
    Composer composer;
    Size size;
    float scale;
    bool full;

    WindowPicture(Composer::RootFn root, Size s, float pixelsPerDip, bool everything)
        : composer(std::move(root)), size(s), scale(pixelsPerDip), full(everything) {
        CHECK(canvas.initOffscreen(size.w, size.h, scale));
        composer.setMeasureCanvas(&canvas);
        composer.setViewport(size.w, size.h);
        frame();
    }
    void frame() {
        if (composer.update()) {
            detail::paintFrame(composer, canvas, size, scale, full);
        }
    }
    void click(Point at) {
        composer.handleMouseMove(at.x, at.y);
        composer.handleMouseDown(at.x, at.y);
        composer.handleMouseUp(at.x, at.y);
        frame();
    }
};

Element Borders() {
    auto wide = watch(true);
    auto choice = watch(0);
    auto name = watch(std::string("Name"));
    const auto none = [] {};
    return Column({.spacing = 9}, Modifier{}.padding(9),
                  Row({.spacing = 9}, Button("One", none, ButtonStyle::Text),
                      Button("Two", none, ButtonStyle::Text)),
                  Dropdown(choice, {"alpha", "beta"}, Modifier{}.width(101)),
                  TextField(name, Modifier{}.width(101)),
                  Section([wide] {
                      return Box(Modifier{}.size(51, 21)
                                     .border(red, wide ? 7.f : 1.f)
                                     .clickable([wide] { wide = !wide; }));
                  }));
}

// Lines lie half outside of what they go around: a frame that draws only what
// changed leaves nothing of them behind.
void test_no_leftover_borders() {
    for (const float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        WindowPicture window(elementRoot(Borders), {240, 200}, scale, false);
        WindowPicture whole(elementRoot(Borders), {240, 200}, scale, true);
        const auto same = [&] {
            // The software Vulkan driver draws half of the pixel next to a clip, so
            // a smooth corner there gets a little darker. A leftover line differs more.
            constexpr int tolerance = 40;
            return std::ranges::equal(window.canvas.pixels().rgba(), whole.canvas.pixels().rgba(),
                                      [](int a, int b) { return std::abs(a - b) <= tolerance; });
        };
        CHECK(same());
        // One, Two, the dropdown (opens, then closes), the text field, the box.
        for (const Point at : {Point{25, 20}, {80, 20}, {40, 60}, {40, 60}, {40, 95}, {30, 130},
                               {30, 130}, {220, 180}}) {
            window.click(at);
            whole.click(at);
            CHECK(same());
        }
    }
    std::printf("ok: borders and focus rings leave nothing behind\n");
}

// Controls beside each other in a Row line up, although their fonts differ.
void test_one_height_of_controls() {
    const State<std::string> name;
    const State<double> speed(12.);
    const State<int> choice(0);
    OffscreenView view(elementRoot([=] {
                           return Row({.spacing = 8}, TextField(name), NumberField(speed),
                                      Button("Add", [] {}), MenuButton("List", {}),
                                      Dropdown(choice, {"alpha", "beta"}),
                                      SegmentedButtons(choice, {"left", "right"}));
                       }),
                       900, 100);
    const Node* row = view.composer().rootNode();
    std::vector<int> heights;
    forEachNodeInGroup(*row->contentGroup,
                       [&heights](const Node& control) { heights.push_back(control.bounds.h); });
    CHECK(heights.size() == 6 && heights[0] > 20);
    CHECK(std::ranges::adjacent_find(heights, std::not_equal_to{}) == heights.end());
    std::printf("ok: fields, buttons and lists are equally tall\n");
}

} // namespace

int main() {
    test_picture();
    test_text_wraps();
    test_popup_and_frames();
    test_scale();
    test_save();
    test_no_leftover_borders();
    test_one_height_of_controls();
    std::printf("Offscreen tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
