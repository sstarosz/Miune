// Miune — tests for drawing into a picture with no window (OffscreenView,
// renderToBitmap): real Direct2D drawing and DirectWrite text, no window.

#include <cstdint>
#include <cstdio>
#include <string>

#include "miune/backend/win32/offscreen.hpp"
#include "miune/miune.hpp"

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
    const State<int> choice = mutableStateOf(-1);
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

void test_popup_and_frames() {
    const State<int> choice = mutableStateOf(-1);
    OffscreenView view(elementRoot([choice] { return Screen(choice); }), 300, 200);
    CHECK(!view.frame()); // nothing changed
    view.click(80, 85);   // opens the dropdown
    CHECK(view.frame());
    const Bitmap p = view.picture();
    CHECK(dark(p, 0, 110, 160, 200) > 20); // its list is drawn too
    std::printf("ok: input, frames and popups\n");
}

void test_scale() {
    const State<int> choice = mutableStateOf(-1);
    const Bitmap p =
        renderToBitmap(elementRoot([choice] { return Screen(choice); }), 300, 200, 2.f);
    CHECK(p.width() == 600 && p.height() == 400);
    if (p.width() != 600) return;
    CHECK(isRed(at(p, 79, 79)) && !isRed(at(p, 81, 20)));
    std::printf("ok: twice the pixels at scale 2\n");
}

void test_save() {
    const State<int> choice = mutableStateOf(-1);
    const Bitmap p = renderToBitmap(elementRoot([choice] { return Screen(choice); }), 120, 80);
    const auto back = decodePng(encodePng(p));
    CHECK(back && back->rgba() == p.rgba());
    std::printf("ok: a picture as a PNG\n");
}

} // namespace

int main() {
    test_picture();
    test_popup_and_frames();
    test_scale();
    test_save();
    std::printf("Offscreen tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
