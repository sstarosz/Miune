// Miune — uses an app with every element at random: the mouse, the keys, text, other sizes of
// the window, also tiny ones. After each step the window must show what is there, and nothing
// may be reported. The same seed gives the same steps on every machine.
//
//   miune_random_use_tests                 what CTest runs
//   miune_random_use_tests 0 5000 400      400 steps with each seed from 0 to 4999

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "every_element.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

namespace {

class RandomUser {
public:
    explicit RandomUser(unsigned seed)
        : m_random(seed), m_scene(elementRoot(every_element::App), m_window.w, m_window.h) {}

    // Returns false at the first mistake, and says what led to it.
    bool use(int steps) {
        for (int step = 0; step < steps; ++step) {
            const std::string did = act(step);
            if (!oneOf(3)) {
                m_scene.frame();   // otherwise one more input before the next frame
            }
            if (!m_scene.errors.empty()) {
                std::printf("  FAIL step %d, %s at (%d, %d), window %d x %d: %s\n", step,
                            did.c_str(), m_at.x, m_at.y, m_window.w, m_window.h,
                            m_scene.errors.front().c_str());
                return false;
            }
        }
        return true;
    }

private:
    std::mt19937 m_random;
    Size m_window{900, 700};
    test::Scene m_scene;
    struct {
        int x = 0;
        int y = 0;
    } m_at;

    // Not a std distribution: each standard library has its own.
    int below(int count) {
        return static_cast<int>(m_random() % static_cast<unsigned>(count));
    }
    bool oneOf(int count) { return below(count) == 0; }
    template <typename T, std::size_t N>
    T pick(const T (&choices)[N]) {
        return choices[below(static_cast<int>(N))];
    }

    std::string act(int step) {
        Composer& composer = m_scene.composer;
        const Mods held[] = {{}, {}, {}, {}, {}, {}, Mods::Shift, Mods::Ctrl};
        const Mods mods = pick(held);
        const PointerButton buttons[] = {PointerButton::Left, PointerButton::Left,
                                         PointerButton::Left, PointerButton::Right};
        const long long timeMs = step * 50LL;   // some clicks are double clicks
        switch (below(12)) {
        case 0:
            m_at = {below(m_window.w + 20) - 10, below(m_window.h + 20) - 10};
            composer.handleMouseMove(m_at.x, m_at.y, mods);
            return "move";
        case 1:
        case 2:
        case 3: {
            const std::vector<const Node*> nodes = m_scene.nodes();
            const Rect bounds = nodes[static_cast<std::size_t>(below(static_cast<int>(
                                          nodes.size())))]->bounds;
            m_at = {bounds.x + below(std::max(1, bounds.w)),
                    bounds.y + below(std::max(1, bounds.h))};
            composer.handleMouseMove(m_at.x, m_at.y);
            composer.handleMouseDown(m_at.x, m_at.y, PointerButton::Left, mods, timeMs);
            composer.handleMouseUp(m_at.x, m_at.y, PointerButton::Left, mods);
            return "click";
        }
        case 4:
            composer.handleMouseDown(m_at.x, m_at.y, pick(buttons), mods, timeMs);
            return "press";
        case 5:
            composer.handleMouseUp(m_at.x, m_at.y, pick(buttons), mods);
            return "release";
        case 6:
            composer.handleMouseWheel(m_at.x, m_at.y, static_cast<float>(below(9) - 4) / 2.f,
                                      oneOf(3), mods);
            return "wheel";
        case 7: {
            // Two of them are not UTF-8.
            const char* const texts[] = {"a", "ż", "1", "9", "-", ".", " ", "漢", "\xff", "\xc5"};
            composer.handleText(pick(texts));
            return "text";
        }
        case 8:
        case 9: {
            const Key keys[] = {Key::Tab,    Key::Tab,   Key::Tab,         Key::Enter,
                                Key::Space,  Key::Escape, Key::Left,       Key::Right,
                                Key::Up,     Key::Down,  Key::Home,        Key::End,
                                Key::PageUp, Key::PageDown, Key::Backspace, Key::Delete,
                                Key::A,      Key::F10,   Key::ContextMenu, Key::O, Key::U,
                                Key::C,      Key::X,     Key::V};
            const Key key = pick(keys);
            composer.handleKeyDown(key, mods, 0, oneOf(5));
            return "key " + std::to_string(static_cast<int>(key));
        }
        case 10:
            if (oneOf(4)) {
                m_window = {30 + below(1500), 30 + below(1100)};
                composer.setViewport(m_window.w, m_window.h);
                return "resize";
            }
            if (oneOf(4)) {
                composer.handleMouseLeave();
                return "leave";
            }
            if (oneOf(4)) {
                composer.handleMouseCancel();
                return "cancel";
            }
            return "nothing";
        default:
            m_scene.advance(below(700));
            return "wait";
        }
    }
};

} // namespace

int main(int argc, char** argv) {
#ifdef __SANITIZE_ADDRESS__
    constexpr int kSeeds = 40;   // a frame takes a hundred times as long
#else
    constexpr int kSeeds = 400;
#endif
    const auto number = [&](int at, int otherwise) {
        return argc > at ? std::atoi(argv[at]) : otherwise;
    };
    const int from = number(1, 0);
    const int to = number(2, kSeeds);
    const int steps = number(3, 300);
    int failed = 0;
    for (int seed = from; seed < to; ++seed) {
        if (!RandomUser(static_cast<unsigned>(seed)).use(steps)) {
            std::printf("  with seed %d\n", seed);
            ++failed;
        }
    }
    std::printf("Random use: %d seeds, %d failed\n", to - from, failed);
    return failed == 0 ? 0 : 1;
}
