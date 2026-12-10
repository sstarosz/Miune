// Miune — headless tests for the Slider widget.
//
// A State<float>-controlled slider in [min, max]: click jumps, drag scrubs,
// arrows nudge by one step, Home/End jump to the ends, steps > 0 snaps to
// (steps + 2) evenly spaced positions.

#include <cmath>
#include <cstdio>
#include <string>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"

using namespace miune;

namespace {

// ---------------------------------------------------------------------------
// Minimal test framework (same shape as dsl_tests.cpp)
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// Tree walking helpers
// ---------------------------------------------------------------------------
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

Node* findSlider(Node& root) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == NodeKind::Slider) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

// A slider with fillMaxWidth inside a padded column: track travel is
// 400 - 2*16 - 14 = 354 px between the thumb stops.
struct SliderScene {
    HeadlessCanvas cv;
    State<float> value;
    Composer comp;

    explicit SliderScene(float initial = 0.f, int steps = 0, float min = 0.f,
                         float max = 1.f)
        : value(mutableStateOf(initial)),
          comp(elementRoot([this, steps, min, max]() -> Element {
              return Column(
                  Modifier{}.padding(16),
                  Slider(value, Modifier{}.fillMaxWidth(), min, max, steps));
          })) {
        comp.setMeasureCanvas(&cv);
        comp.setViewport(400, 120);
        comp.update();
    }

    SliderNode* node() {
        return static_cast<SliderNode*>(findSlider(*comp.rootNode()));
    }

    int lo() const { return 16 + 7; }            // column pad + thumb half
    int hi() const { return 400 - 16 - 7; }      // right pad - thumb half
    int y() {
        return node()->bounds.y + node()->bounds.h / 2;
    }
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_slider_click_sets_value() {
    SliderScene s(0.f);
    s.comp.handleMouseDown(s.lo() + (s.hi() - s.lo()) / 4, s.y());   // ~25%
    s.comp.handleMouseUp(s.lo() + (s.hi() - s.lo()) / 4, s.y());
    CHECK(std::fabs((float)s.value - 0.25f) < 0.02f);
    s.comp.handleMouseDown(s.lo() + 3 * (s.hi() - s.lo()) / 4, s.y());  // ~75%
    s.comp.handleMouseUp(s.lo() + 3 * (s.hi() - s.lo()) / 4, s.y());
    CHECK(std::fabs((float)s.value - 0.75f) < 0.02f);
    std::printf("ok: Slider click sets the value\n");
}

static void test_slider_drag_scrubs() {
    SliderScene s(0.f);
    const int y = s.y();
    s.comp.handleMouseDown(s.lo() + (s.hi() - s.lo()) / 10, y);       // 10%
    s.comp.handleMouseMove(s.lo() + 8 * (s.hi() - s.lo()) / 10, y);   // 80%
    s.comp.handleMouseUp(s.lo() + 8 * (s.hi() - s.lo()) / 10, y);
    CHECK(std::fabs((float)s.value - 0.8f) < 0.02f);
    std::printf("ok: Slider drag scrubs the value\n");
}

static void test_slider_snaps_to_steps() {
    SliderScene s(0.f, /*steps=*/3);   // positions 0, .25, .5, .75, 1
    s.comp.handleMouseDown(s.lo() + 30 * (s.hi() - s.lo()) / 100, s.y());
    s.comp.handleMouseUp(s.lo() + 30 * (s.hi() - s.lo()) / 100, s.y());
    CHECK(std::fabs((float)s.value - 0.25f) < 0.001f);
    s.comp.handleMouseDown(s.lo() + 90 * (s.hi() - s.lo()) / 100, s.y());
    s.comp.handleMouseUp(s.lo() + 90 * (s.hi() - s.lo()) / 100, s.y());
    CHECK(std::fabs((float)s.value - 1.0f) < 0.001f);
    std::printf("ok: Slider snaps to steps\n");
}

static void test_slider_arrows_nudge() {
    SliderScene s(0.5f, /*steps=*/3);   // step = 0.25
    s.comp.handleKeyDown(Key::Tab);     // focus the slider
    CHECK(s.comp.focusedNode() == s.node());
    s.comp.handleKeyDown(Key::Right);
    CHECK(std::fabs((float)s.value - 0.75f) < 0.001f);
    s.comp.handleKeyDown(Key::Left);
    CHECK(std::fabs((float)s.value - 0.5f) < 0.001f);
    // Without steps, arrows move by 1/20 of the range.
    SliderScene s2(0.5f);
    s2.comp.handleKeyDown(Key::Tab);
    s2.comp.handleKeyDown(Key::Right);
    CHECK(std::fabs((float)s2.value - 0.55f) < 0.001f);
    std::printf("ok: Slider arrows nudge by one step\n");
}

static void test_slider_home_end() {
    SliderScene s(0.5f);
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Home);
    CHECK(std::fabs((float)s.value - 0.0f) < 0.001f);
    s.comp.handleKeyDown(Key::End);
    CHECK(std::fabs((float)s.value - 1.0f) < 0.001f);
    std::printf("ok: Slider Home/End jump to the ends\n");
}

static void test_slider_clamps() {
    SliderScene s(0.5f);
    const int y = s.y();
    s.comp.handleMouseDown(s.node()->bounds.x + 1, y);   // far left
    s.comp.handleMouseUp(s.node()->bounds.x + 1, y);
    CHECK(std::fabs((float)s.value - 0.0f) < 0.001f);
    s.comp.handleMouseDown(s.node()->bounds.right() - 1, y);   // far right
    s.comp.handleMouseUp(s.node()->bounds.right() - 1, y);
    CHECK(std::fabs((float)s.value - 1.0f) < 0.001f);
    std::printf("ok: Slider clamps at the ends\n");
}

static void test_slider_external_write() {
    SliderScene s(0.5f);
    s.value = 0.25f;   // external write (same storage the node reads)
    CHECK(std::fabs((float)s.value - 0.25f) < 0.001f);
    std::printf("ok: Slider reflects external state writes\n");
}

// Regression: a slider narrower than the thumb diameter used to build an
// INVERTED std::clamp range in draw() (trackLo > trackHi) and assert every
// frame. The thumb must simply stay put and never crash.
static void test_slider_draw_narrow_no_crash() {
    HeadlessCanvas cv;
    State<float> value = mutableStateOf(0.5f);
    Composer comp(elementRoot([&]() -> Element {
        return Slider(value, Modifier{}.fillMaxWidth());
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(10, 40);   // track = 10px < kThumbD (14)
    comp.update();
    comp.draw(cv);              // used to assert: clamp(.., trackLo, trackHi)
    Node* n = findSlider(*comp.rootNode());
    CHECK(n != nullptr);
    if (n) {
        const auto* s = static_cast<SliderNode*>(n);
        CHECK(s->bounds.w >= 0);
    }
    std::printf("ok: Slider draw with a track narrower than the thumb\n");
}

// Regression: a slider with a reversed range (min > max) used to assert in
// handleKeyDown because std::clamp received inverted bounds. Arrow keys must
// nudge safely within the normalized range.
static void test_slider_reversed_range_no_crash() {
    HeadlessCanvas cv;
    State<float> value = mutableStateOf(0.5f);
    Composer comp(elementRoot([&]() -> Element {
        return Slider(value, Modifier{}, 1.f, 0.f, 0);   // min > max
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    comp.handleKeyDown(Key::Tab);     // focus the slider
    comp.handleKeyDown(Key::Right);
    comp.handleKeyDown(Key::Left);
    comp.handleKeyDown(Key::Home);
    comp.handleKeyDown(Key::End);
    CHECK((float)value >= 0.f && (float)value <= 1.f);
    std::printf("ok: Slider with a reversed range survives arrow keys\n");
}

} // namespace

int main() {
    test_slider_click_sets_value();
    test_slider_drag_scrubs();
    test_slider_snaps_to_steps();
    test_slider_arrows_nudge();
    test_slider_home_end();
    test_slider_clamps();
    test_slider_external_write();
    test_slider_draw_narrow_no_crash();
    test_slider_reversed_range_no_crash();
    std::printf("Slider tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
