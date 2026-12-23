// Miune — the Vulkan canvas without a window: it draws into a picture in
// memory, which is compared with the software rasterizer's.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "miune/backend/vulkan/vulkan_canvas.hpp"
#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/geometry.hpp"
#include "visual_harness.hpp"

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

constexpr int kWidth = 280;
constexpr int kHeight = 180;
constexpr Color kWhite{255, 255, 255, 255};
constexpr Color kRed{200, 30, 30, 255};
constexpr Color kGreen{30, 180, 60, 255};
constexpr Color kBlue{30, 60, 200, 255};

Color pixelOf(const Bitmap& picture, int x, int y) {
    const std::size_t offset = (static_cast<std::size_t>(y) * picture.width() + x) * 4;
    const auto& rgba = picture.rgba();
    return {rgba[offset], rgba[offset + 1], rgba[offset + 2], rgba[offset + 3]};
}

bool nearColor(Color actual, Color expected, int tolerance = 4) {
    return std::abs(actual.r - expected.r) <= tolerance &&
           std::abs(actual.g - expected.g) <= tolerance &&
           std::abs(actual.b - expected.b) <= tolerance;
}

void drawScene(Canvas& canvas) {
    canvas.fillRect(Rect{0, 0, kWidth, kHeight}, kWhite);
    canvas.fillRect(Rect{20, 80, 40, 40}, kGreen);
    canvas.fillRoundedRect(Rect{80, 20, 40, 40}, 8.f, kBlue);
    canvas.pushClip(Rect{10, 10, 50, 50});
    canvas.fillRect(Rect{0, 0, 200, 40}, kRed);
    canvas.popClip();
    canvas.fillPolygon({{200, 80}, {250, 80}, {225, 105}, {250, 130}, {200, 130}}, kGreen);
    canvas.pushTransform(Affine2D::translate(130.f, 110.f) * Affine2D::rotate(30.f));
    canvas.fillRect(Rect{-20, -10, 40, 20}, kRed);
    canvas.popTransform();
}

// How many pixels are not the software rasterizer's. Edges are soft in one and
// hard in the other, so up to half a step apart.
int differingPixels(const Bitmap& picture) {
    visualtest::RasterCanvas reference;
    reference.resize(kWidth, kHeight);
    reference.beginFrame();
    drawScene(reference);
    reference.endFrame();
    int differing = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const std::uint32_t expected = reference.pixelAt(x, y);
            const Color color{static_cast<std::uint8_t>(expected >> 16),
                              static_cast<std::uint8_t>(expected >> 8),
                              static_cast<std::uint8_t>(expected), 255};
            if (!nearColor(pixelOf(picture, x, y), color, 140)) ++differing;
        }
    }
    return differing;
}

} // namespace

int main() {
    VulkanCanvas canvas;
    CHECK(!canvas.initOffscreen(0, kHeight));
    CHECK(!canvas.init(nullptr));
#ifndef _WIN32
    CHECK(!canvas.init(&canvas)); // no window support; the next start is a new one
#endif
    CHECK(!canvas.ok());
    if (!canvas.initOffscreen(kWidth, kHeight)) {
        std::printf("vulkan offscreen tests: SKIPPED (no Vulkan device/driver)\n");
        return g_runner.failed == 0 ? 0 : 1;
    }
    CHECK(canvas.ok());
    CHECK(canvas.pixels().empty()); // nothing drawn yet

    canvas.beginFrame();
    drawScene(canvas);
    canvas.endFrame();
    const Bitmap first = canvas.pixels();
    CHECK(first.width() == kWidth && first.height() == kHeight);
    if (first.empty()) return 1;
    const int differing = differingPixels(first);
    std::printf("  %d px differ from the software rasterizer\n", differing);
    CHECK(differing < 40);
    CHECK(nearColor(pixelOf(first, 40, 100), kGreen)); // R, G, B in this order
    CHECK(nearColor(pixelOf(first, 100, 40), kBlue));
    CHECK(nearColor(pixelOf(first, 30, 30), kRed));
    CHECK(nearColor(pixelOf(first, 70, 30), kWhite)); // outside the clip
    CHECK(pixelOf(first, 0, 0).a == 255);

    // A frame keeps what it does not draw over, for repaints of a part.
    canvas.beginFrame();
    canvas.fillRect(Rect{20, 80, 40, 40}, kRed);
    canvas.strokeRoundedRect(Rect{140, 20, 40, 40}, 8.f, 4.f, kRed);
    canvas.drawPolyline({{10.f, 150.f}, {80.f, 150.f}, {80.f, 170.f}}, kBlue, 4.f);
    canvas.endFrame();
    const Bitmap second = canvas.pixels();
    CHECK(nearColor(pixelOf(second, 40, 100), kRed));
    CHECK(nearColor(pixelOf(second, 100, 40), kBlue));
    CHECK(nearColor(pixelOf(second, 160, 20), kRed)); // the ring's line, and inside it
    CHECK(nearColor(pixelOf(second, 160, 40), kWhite));
    CHECK(nearColor(pixelOf(second, 40, 150), kBlue)); // both parts of the line
    CHECK(nearColor(pixelOf(second, 80, 165), kBlue));

    // An empty frame changes nothing, and neither does a resize: there is no window.
    canvas.beginFrame();
    canvas.endFrame();
    canvas.resize(nullptr);
    CHECK(canvas.ok());
    CHECK(canvas.pixels().rgba() == second.rgba());

    // Many frames in a row, as an animation draws them.
    for (int step = 0; step < 50; ++step) {
        canvas.beginFrame();
        canvas.fillRect(Rect{0, 0, kWidth, kHeight}, step % 2 == 0 ? kRed : kGreen);
        canvas.endFrame();
    }
    CHECK(nearColor(pixelOf(canvas.pixels(), 140, 90), kGreen));

    // Two pixels a DIP.
    VulkanCanvas large;
    CHECK(large.initOffscreen(100, 50, 2.f));
    large.beginFrame();
    large.fillRect(Rect{0, 0, 100, 50}, kWhite);
    large.fillRect(Rect{10, 10, 20, 20}, kBlue);
    large.endFrame();
    const Bitmap scaled = large.pixels();
    CHECK(scaled.width() == 200 && scaled.height() == 100);
    if (scaled.empty()) return 1;
    CHECK(nearColor(pixelOf(scaled, 19, 30), kWhite));
    CHECK(nearColor(pixelOf(scaled, 20, 30), kBlue));
    CHECK(nearColor(pixelOf(scaled, 59, 30), kBlue));
    CHECK(nearColor(pixelOf(scaled, 60, 30), kWhite));

    std::printf("vulkan offscreen tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
