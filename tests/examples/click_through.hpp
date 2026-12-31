// Miune — uses a whole example as a person would, without a window: at several
// sizes, everything is clicked, typed into and scrolled. After each step, all of it
// must be in reach, and the window must show what is there.
#pragma once

#include <cstdio>
#include <vector>

#include "miune/miune.hpp"
#include "miune/testing/recording_canvas.hpp"

namespace miune_tests {

// `opened`: the size of the example's window. Returns the number of mistakes.
inline int clickThrough(const miune::Composer::RootFn& root, miune::Size opened) {
    using namespace miune;
    // As it opens, on a full screen of 1920 x 1080 at 125 %, and small.
    const Size sizes[] = {opened, {1536, 790}, {480, 400}};
#ifdef __SANITIZE_ADDRESS__
    constexpr int kApart = 3;   // fewer places, since a frame takes a hundred times as long
#else
    constexpr int kApart = 1;
#endif
    int mistakes = 0;
    int steps = 0;
    for (const Size size : sizes) {
        test::Scene scene(root, size.w, size.h);
        bool allInReach = true;
        const auto step = [&](const auto& input) {
            ++steps;
            input();
            scene.frame();
            scene.advance(60);
            const std::vector<const Node*> lost = scene.outOfReach();
            if (allInReach && !lost.empty()) {   // once a size
                allInReach = false;
                ++mistakes;
                const Rect& at = lost.front()->bounds;
                std::printf("  FAIL %d x %d: %zu elements out of reach, the first (kind %d) at "
                            "(%d, %d), %d x %d\n",
                            size.w, size.h, lost.size(), static_cast<int>(lost.front()->kind), at.x,
                            at.y, at.w, at.h);
            }
        };
        step([] {});
        const auto key = [&](Key pressed) {
            step([&] { scene.composer.handleKeyDown({.key = pressed}); });
        };
        for (int page = 0; page < 6; ++page) {
            for (int y = 6; y < size.h; y += 17 * kApart) {
                for (int x = 11; x < size.w; x += 41 * kApart) {
                    step([&] { scene.composer.handleMouseMove(x, y); });
                    step([&] { scene.composer.handleMouseDown(x, y); });
                    step([&] { scene.composer.handleMouseUp(x, y); });
                }
                step([&] { scene.composer.handleText("a"); });
                key(Key::Escape);
            }
            step([&] { scene.composer.handleMouseWheel(3, 3, -4); });
        }
        for (int tab = 0; tab < 40; ++tab) {
            for (const Key pressed : {Key::Tab, Key::Space, Key::Down, Key::Enter, Key::Escape}) {
                key(pressed);
            }
        }
        for (const std::string& error : scene.errors) {
            std::printf("  FAIL %d x %d: %s\n", size.w, size.h, error.c_str());
        }
        mistakes += static_cast<int>(scene.errors.size());
    }
    std::printf("%d steps, %d mistakes\n", steps, mistakes);
    return mistakes;
}

} // namespace miune_tests
