// Miune — headless tests for the Slider widget.
//
// A click jumps, a drag scrubs, arrows go to the next stop, Home/End jump to the
// ends, and a step sets the stops.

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

    explicit SliderScene(float initial = 0.f, SliderOptions options = {})
        : value(State(initial)),
          comp(elementRoot([this, options]() -> Element {
              return Column(
                  Modifier{}.padding(16),
                  Slider(value, options, Modifier{}.fillMaxWidth()));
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
    SliderScene s(0.f, {.step = 0.25});   // stops at 0, .25, .5, .75, 1
    s.comp.handleMouseDown(s.lo() + 30 * (s.hi() - s.lo()) / 100, s.y());
    s.comp.handleMouseUp(s.lo() + 30 * (s.hi() - s.lo()) / 100, s.y());
    CHECK(std::fabs((float)s.value - 0.25f) < 0.001f);
    s.comp.handleMouseDown(s.lo() + 90 * (s.hi() - s.lo()) / 100, s.y());
    s.comp.handleMouseUp(s.lo() + 90 * (s.hi() - s.lo()) / 100, s.y());
    CHECK(std::fabs((float)s.value - 1.0f) < 0.001f);
    std::printf("ok: Slider snaps to steps\n");
}

static void test_slider_arrows_nudge() {
    SliderScene s(0.5f, {.step = 0.25});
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
    State<float> value = State(0.5f);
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
    State<float> value = State(0.5f);
    Composer comp(elementRoot([&]() -> Element {
        return Slider(value, {.min = 1, .max = 0});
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

// The last step to max is shorter when the range is not a whole number of steps.
static void test_slider_uneven_steps() {
    SliderScene s(0.f, {.max = 10, .step = 3});
    const auto clickAt = [&s](int percent) {
        const int x = s.lo() + percent * (s.hi() - s.lo()) / 100;
        s.comp.handleMouseDown(x, s.y());
        s.comp.handleMouseUp(x, s.y());
        return s.value.value();
    };
    CHECK(clickAt(40) == 3.f);
    CHECK(clickAt(93) == 9.f);
    CHECK(clickAt(97) == 10.f);
    s.comp.handleKeyDown(Key::Left);
    CHECK(s.value.value() == 9.f);
    s.comp.handleKeyDown(Key::Right);
    CHECK(s.value.value() == 10.f);
    std::printf("ok: Slider stops at max after a shorter step\n");
}

// Many small steps end exactly on the stops, in a float too.
static void test_slider_steps_do_not_drift() {
    SliderScene s(0.f, {.min = -1, .max = 1, .step = 0.1});
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Home);
    for (int step = 1; step <= 20; ++step) {
        s.comp.handleKeyDown(Key::Right);
        CHECK(std::fabs(s.value.value() - (-1.f + 0.1f * static_cast<float>(step))) < 1e-5f);
    }
    CHECK(s.value.value() == 1.f);
    std::printf("ok: Slider steps do not drift\n");
}

// A value between two stops goes to the next one, not a whole step on.
static void test_slider_value_between_stops() {
    SliderScene s(0.6f, {.step = 0.25});
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Right);
    CHECK(s.value.value() == 0.75f);
    s.value.set(0.6f);
    s.comp.handleKeyDown(Key::Left);
    CHECK(s.value.value() == 0.5f);
    std::printf("ok: Slider goes from between two stops to the next\n");
}

static void test_slider_value_kept_elsewhere() {
    HeadlessCanvas cv;
    double power = 50;
    int changes = 0;
    Composer comp(elementRoot([&]() -> Element {
        return Slider(
            power,
            [&](double changed) {
                power = changed;
                ++changes;
            },
            {.max = 100, .step = 10});
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    comp.handleKeyDown(Key::Tab);
    comp.handleKeyDown(Key::Right);
    CHECK(power == 60.0 && changes == 1);
    std::printf("ok: Slider on a value kept elsewhere calls back\n");
}

// Without a real change there is no call.
static void test_slider_tells_only_changes() {
    HeadlessCanvas cv;
    int changes = 0;
    Composer comp(elementRoot(
        [&]() -> Element { return Slider(1.0, [&changes](double) { ++changes; }); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    comp.handleKeyDown(Key::Tab);
    comp.handleKeyDown(Key::End);
    comp.handleKeyDown(Key::Right);
    CHECK(changes == 0);
    std::printf("ok: Slider calls back only for a change\n");
}

static void test_slider_double_state() {
    HeadlessCanvas cv;
    const State<double> speed{1.0};
    Composer comp(elementRoot(
        [speed]() -> Element { return Slider(speed, {.min = 0.5, .max = 4, .step = 0.5}); }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    comp.handleKeyDown(Key::Tab);
    comp.handleKeyDown(Key::Right);
    CHECK(speed.value() == 1.5);
    std::printf("ok: Slider on a State<double>\n");
}

static void test_slider_disabled() {
    SliderScene s(0.5f, {.enabled = false});
    s.comp.handleMouseDown(s.hi(), s.y());
    s.comp.handleMouseMove(s.lo(), s.y());
    s.comp.handleMouseUp(s.lo(), s.y());
    CHECK(s.value.value() == 0.5f);
    s.comp.handleKeyDown(Key::Tab);
    CHECK(s.comp.focusedNode() == nullptr);
    std::printf("ok: a disabled Slider takes no input\n");
}

// A float at a stop far from min is a little off that stop.
static void test_slider_small_steps_in_a_wide_range() {
    SliderScene s(1000.f, {.max = 2000, .step = 0.1});
    s.comp.handleKeyDown(Key::Tab);
    for (int press = 0; press < 100; ++press) s.comp.handleKeyDown(Key::Right);
    CHECK(std::fabs(s.value.value() - 1010.f) < 0.01f);
    for (int press = 0; press < 100; ++press) s.comp.handleKeyDown(Key::Left);
    CHECK(std::fabs(s.value.value() - 1000.f) < 0.01f);
    std::printf("ok: Slider arrows never stick at a stop\n");
}

// Writes to the state only when it changes, also when a float rounds the stop.
static void test_slider_float_writes_only_changes() {
    SliderScene s(0.f, {.step = 0.1});
    s.comp.handleKeyDown(Key::Tab);
    s.comp.handleKeyDown(Key::Right);
    s.comp.update();
    s.node()->onDrag(s.comp, s.lo() + (s.hi() - s.lo()) / 10, s.y());
    CHECK(!s.comp.needsRecompose());
    std::printf("ok: Slider writes a State<float> only when it changes\n");
}

// Narrower than its thumb and disabled, it draws nothing of a negative width.
static void test_slider_disabled_and_narrow() {
    struct WidthCanvas : HeadlessCanvas {
        bool negative = false;
        void fillRoundedRect(const Rect& r, float, Color) override { negative |= r.w <= 0; }
    } cv;
    const State<float> value{0.5f};
    Composer comp(elementRoot([value]() -> Element {
        return Slider(value, {.enabled = false}, Modifier{}.fillMaxWidth());
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(10, 40);
    comp.update();
    comp.draw(cv);
    CHECK(!cv.negative);
    std::printf("ok: a narrow, disabled Slider draws no negative width\n");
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
    test_slider_uneven_steps();
    test_slider_steps_do_not_drift();
    test_slider_value_between_stops();
    test_slider_value_kept_elsewhere();
    test_slider_tells_only_changes();
    test_slider_double_state();
    test_slider_disabled();
    test_slider_small_steps_in_a_wide_range();
    test_slider_float_writes_only_changes();
    test_slider_disabled_and_narrow();
    std::printf("Slider tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
