// Miune — text of the Vulkan canvas: what is measured, and that the ink lands
// inside of it. The fonts are those of the machine, so no exact sizes.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "miune/backend/vulkan/vulkan_canvas.hpp"
#include "miune/core/canvas.hpp"
#include "miune/core/element.hpp"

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
Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

constexpr int kWidth = 400;
constexpr int kHeight = 120;
constexpr Color kWhite{255, 255, 255, 255};
constexpr Color kBlack{0, 0, 0, 255};

// The box around the dark pixels, in pixels.
struct Ink {
    int left = kWidth * 4;
    int top = kHeight * 4;
    int right = -1;
    int bottom = -1;
    long long darkness = 0;
    bool empty() const { return right < 0; }
};

Ink inkIn(const Bitmap& picture) {
    Ink ink;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const std::size_t offset = (static_cast<std::size_t>(y) * picture.width() + x) * 4;
            const int dark = 255 - picture.rgba()[offset + 1];
            ink.darkness += dark;
            if (dark < 64) continue;
            ink.left = std::min(ink.left, x);
            ink.right = std::max(ink.right, x);
            ink.top = std::min(ink.top, y);
            ink.bottom = std::max(ink.bottom, y);
        }
    }
    return ink;
}

Ink inkOf(VulkanCanvas& canvas, std::string_view text, const Font& font, Point at,
          const Affine2D& transform = {}) {
    canvas.beginFrame();
    canvas.fillRect(Rect{0, 0, kWidth, kHeight}, kWhite);
    canvas.pushTransform(transform);
    canvas.drawText(text, font, kBlack, at);
    canvas.popTransform();
    canvas.endFrame();
    return inkIn(canvas.pixels());
}

} // namespace

int main() {
    VulkanCanvas canvas;
    if (!canvas.initOffscreen(kWidth, kHeight)) {
        std::printf("vulkan text tests: SKIPPED (no Vulkan device/driver)\n");
        return 0;
    }
    const Font font{.size = 20};
    const auto widthOf = [&](std::string_view text) { return canvas.measureText(text, font).w; };

    // ---- measuring ----
    const Size hello = canvas.measureText("Hello", font);
    CHECK(hello.w > 20 && hello.w < 100);
    CHECK(hello.h >= 20 && hello.h < 40);
    CHECK(canvas.measureText("", font).w == 0);
    CHECK(widthOf("Hello ") > hello.w); // the caret goes past a space
    CHECK(widthOf("iiii") < widthOf("WWWW"));
    CHECK(canvas.measureText("Hello", Font{.size = 40}).w > hello.w * 3 / 2);
    CHECK(canvas.measureText("Hello\nHello", font).w == hello.w);
    CHECK(canvas.measureText("Hello\nHello", font).h >= hello.h * 2 - 1);
    CHECK(canvas.measureText("Hello", Font{.family = "No Such Font", .size = 20}).w > 20);

    // A mark sits on its letter and takes no room.
    CHECK(std::abs(widthOf("e\u0301e\u0301") - widthOf("ee")) <= 2);

    // Bytes that are not UTF-8 are drawn as something, not read past.
    CHECK(widthOf("\xff\xfe") > 0);
    CHECK(widthOf("a\xe2\x82") > widthOf("a"));

    // ---- drawing ----
    for (const std::string_view text :
         {"Hello, gjpqy", "Za\u017c\u00f3\u0142\u0107 g\u0119\u015bl\u0105 ja\u017a\u0144",
          "a = 10 \u00b0/s"}) {
        const Size size = canvas.measureText(text, font);
        const Ink ink = inkOf(canvas, text, font, {30.f, 40.f});
        CHECK(!ink.empty());
        CHECK(ink.left >= 28 && ink.right <= 30 + size.w + 2);
        CHECK(ink.right >= 30 + size.w - 8);
        CHECK(ink.top >= 39 && ink.bottom <= 40 + size.h + 1);
    }
    CHECK(inkOf(canvas, "   ", font, {30.f, 40.f}).empty());

    const Ink regular = inkOf(canvas, "Hello", font, {30.f, 40.f});
    const Ink bold = inkOf(canvas, "Hello", Font{.size = 20, .weight = FontWeight::Bold},
                           {30.f, 40.f});
    CHECK(bold.darkness > regular.darkness * 11 / 10);

    // Half a pixel to the right moves the ink, but keeps how much there is.
    const Ink moved = inkOf(canvas, "Hello", font, {30.5f, 40.f});
    CHECK(moved.darkness > regular.darkness * 9 / 10 &&
          moved.darkness < regular.darkness * 11 / 10);

    // Zoomed text is rasterized at its final size and has the same proportions.
    const Ink zoomed = inkOf(canvas, "Hello", font, {10.f, 5.f}, Affine2D::scale(3.f));
    const float widthRatio = static_cast<float>(zoomed.right - zoomed.left) /
                             static_cast<float>(regular.right - regular.left);
    CHECK(widthRatio > 2.8f && widthRatio < 3.2f);

    // A Text in a narrow column: its lines stay in it, one below the other.
    Composer composer(elementRoot([&font] {
        return Column(Modifier{}.width(120), Text("The ship keeps its heading",
                                                  {.font = font, .color = kBlack}));
    }));
    composer.setMeasureCanvas(&canvas);
    composer.setViewport(kWidth, kHeight);
    composer.update();
    canvas.beginFrame();
    canvas.fillRect(Rect{0, 0, kWidth, kHeight}, kWhite);
    composer.draw(canvas);
    canvas.endFrame();
    const Ink wrapped = inkIn(canvas.pixels());
    CHECK(wrapped.right > 60 && wrapped.right <= 121);
    CHECK(wrapped.bottom > hello.h && wrapped.bottom <= hello.h * 4);

    // Turned by a quarter, it runs down.
    const Ink turned = inkOf(canvas, "Hello", font, {0.f, 0.f},
                             Affine2D::translate(100.f, 10.f) * Affine2D::rotate(90.f));
    CHECK(turned.bottom - turned.top > turned.right - turned.left);

    std::printf("vulkan text tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
