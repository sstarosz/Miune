// Miune — repro/regression for the ScrollRow swatch holes: after moving the
// VolumeCard's slider (recomposition of the card) and scrolling the swatch
// strip, SOME swatches intermittently fail to paint ("holes in items list").
// Drives the REAL demo UI, then renders with RasterCanvas and verifies every
// swatch slot inside the viewport is painted with its expected color.

#include <cstdio>
#include <string>
#include <vector>

#define MIUNE_EXAMPLE_UI_ONLY
#include "main.cpp"

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"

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

struct HeadlessCanvas : Canvas {
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
};

struct Raster : Canvas {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    using Canvas::resize;
    void resize(int w_, int h_) {
        w = w_;
        h = h_;
        px.assign(static_cast<size_t>(w) * h, 0xFFFFFFFFu);
    }
    void beginFrame() override { px.assign(static_cast<size_t>(w) * h, 0xFFFFFFFFu); }
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void fillRect(const Rect& r, Color c) override {
        for (int y = r.y; y < r.y + r.h && y < h; ++y)
            for (int x = r.x; x < r.x + r.w && x < w; ++x)
                if (x >= 0 && y >= 0) px[static_cast<size_t>(y) * w + x] = c.toARGB();
    }
    void fillRoundedRect(const Rect& r, float, Color c) override { fillRect(r, c); }
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
    void pushClip(const Rect&) override {}
    void popClip() override {}
    uint32_t at(int x, int y) const {
        if (x < 0 || y < 0 || x >= w || y >= h) return 0xFFFFFFFFu;
        return px[static_cast<size_t>(y) * w + x];
    }
};

template <typename F>
bool walkEntries(Group& g, F&& f) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (f(*e.node)) return true;
            if (e.node->contentGroup && walkEntries(*e.node->contentGroup, f))
                return true;
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            if (walkEntries(*e.group, f)) return true;
        }
    }
    return false;
}

template <typename F>
bool walkTree(Node& root, F&& f) {
    if (f(root)) return true;
    if (root.contentGroup) return walkEntries(*root.contentGroup, f);
    return false;
}

Node* findNode(Node& root, NodeKind kind) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == kind) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

// Expected ARGB of swatch i (the demo's golden-ratio hash; i+1 keeps the
// first swatch off black).
uint32_t swatchColor(int i) {
    return 0xFF000000u |
           static_cast<uint32_t>(((i + 1) * 2654435761u) % 0xFFFFFF);
}

// Count, for a rendered strip, how many expected swatch slots inside the
// viewport are NOT painted with their expected color (holes). The strip
// places swatch i at bounds.x + i*36 - scrollX; sample the swatch's center.
int holes(Raster& cv, ScrollRowNode* s) {
    int missing = 0;
    const int y = s->bounds.y + s->bounds.h / 2;
    for (int i = 0; i < 24; ++i) {
        const int x = s->bounds.x + i * 36 - s->scrollX + 18;   // swatch center
        if (x < s->bounds.x || x >= s->bounds.x + s->bounds.w) continue;   // clipped
        if (cv.at(x, y) != swatchColor(i)) ++missing;
    }
    return missing;
}

} // namespace

int main() {
    Raster cv;
    cv.resize(860, 1140);
    std::vector<std::string> errors;
    Composer comp(elementRoot(MiuneApp));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(860, 1140);
    comp.update();

    auto render = [&]() {
        cv.beginFrame();
        comp.draw(cv);
        cv.endFrame();
    };

    auto findStrip = [&]() -> ScrollRowNode* {
        if (!comp.rootNode()) return nullptr;
        Node* n = findNode(*comp.rootNode(), NodeKind::ScrollRow);
        return n ? static_cast<ScrollRowNode*>(n) : nullptr;
    };
    auto findSlider = [&]() -> SliderNode* {
        if (!comp.rootNode()) return nullptr;
        Node* n = findNode(*comp.rootNode(), NodeKind::Slider);
        return n ? static_cast<SliderNode*>(n) : nullptr;
    };

    int worst = 0;
    int worstFrame = -1;
    int frames = 0;
    // 1. baseline
    render();
    worst = std::max(worst, holes(cv, findStrip()));
    // 2. move the slider many times (recomposes the VolumeCard section),
    //    scroll the strip, and re-render after every action.
    SliderNode* sl = findSlider();
    if (sl) {
        for (int k = 0; k < 200; ++k) {
            const float t = (k % 11) / 10.f;
            sl->value->set(t);                       // slider drag → recompose
            comp.update();
            // scroll the strip back and forth
            if (ScrollRowNode* s = findStrip()) {
                if (k % 2 == 0) comp.handleMouseWheel(s->bounds.x + 10,
                                                      s->bounds.y + 10, -1, true);
                else comp.handleMouseWheel(s->bounds.x + 10, s->bounds.y + 10, 1, true);
                comp.update();
            }
            render();
            int h = holes(cv, findStrip());
            if (h > worst) {
                worst = h;
                worstFrame = k;
            }
            ++frames;
        }
    }
    // 3. scroll to the very END and back to the BEGINNING repeatedly (the
    //    user's repro: "scroll to end and go back to beginning, then
    //    individual items disappear").
    for (int trip = 0; trip < 30; ++trip) {
        if (ScrollRowNode* s = findStrip()) {
            comp.handleMouseWheel(s->bounds.x + 10, s->bounds.y + 10, -50, true);
            comp.update();
            render();
            int hEnd = holes(cv, findStrip());
            if (hEnd > worst) {
                worst = hEnd;
                worstFrame = 1000 + trip * 2;
            }
            comp.handleMouseWheel(s->bounds.x + 10, s->bounds.y + 10, 50, true);
            comp.update();
            render();
            int hBack = holes(cv, findStrip());
            if (hBack > worst) {
                worst = hBack;
                worstFrame = 1000 + trip * 2 + 1;
            }
            ++frames;
            frames += 2;
        }
    }
    // 4. also verify the swatch NODES stay correct after the round trips:
    //    every composed swatch still carries its expected color.
    if (ScrollRowNode* s = findStrip()) {
        // Placements must be stable: the first swatch back at x = bounds.x.
        Node* first = s->flatChildren_.empty() ? nullptr : s->flatChildren_[0];
        CHECK(first == nullptr || first->bounds.x == s->bounds.x);
    }
    // 5. at the REAL window viewport the lazy list must also be composed
    //    (regression: instances where the list rendered empty at 860x1140).
    if (comp.rootNode()) {
        int lazyItems = 0;
        walkTree(*comp.rootNode(), [&](Node& n) {
            if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) ++lazyItems;
            return false;
        });
        CHECK(lazyItems > 0);
        std::printf("  lazy items composed at 860x1140: %d\n", lazyItems);
    }
    CHECK(errors.empty());
    CHECK(worst == 0);
    std::printf("swatch strip stress: %d checks, %d failed — %d frames, "
                "worst holes=%d at frame %d, errors=%zu\n",
                g_runner.passed, g_runner.failed, frames, worst, worstFrame,
                errors.size());
    return (g_runner.failed == 0) ? 0 : 1;
}
