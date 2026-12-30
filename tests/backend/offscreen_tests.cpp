// Miune — tests for drawing into a picture with no window (OffscreenView,
// renderToBitmap): real drawing and text, no window.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "miune/backend/offscreen.hpp"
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

} // namespace

int main() {
    test_picture();
    test_text_wraps();
    test_popup_and_frames();
    test_scale();
    test_save();
    std::printf("Offscreen tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
