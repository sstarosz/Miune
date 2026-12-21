// Miune — headless reproduction of the dark-mode + interaction crash.
//
// The user's report: "It does not crash, but when I start interacting with
// the UI after a few seconds it crashes" — reliably after enabling dark mode
// and clicking the counter buttons in the Debug build.
//
// The existing stress tests only exercised the composer through direct state
// writes (`n = n + 1`) as "interaction". This test instead drives the REAL
// demo UI (examples/demo/main.cpp — the exact same code the windowed app
// runs) through the REAL input path: handleMouseDown/handleMouseUp on the
// actual node bounds, interleaved with effect ticks + recomposition, exactly
// like the app's WM_TIMER / WM_PAINT / WM_LBUTTONDOWN cycle.
//
// If the crash is in the composer/DSL it reproduces here deterministically
// (in-process, no window/DPI/foreground), and it can be debugged with a clean
// stack under the VS debugger.
//
// The file also hosts the app-behavior regression tests that grew out of that
// work: a pressed node removed by reconciliation must not leave a dangling
// interaction pointer, and a throwing composable must be contained by the
// engine's error boundary instead of killing the host loop.

#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#define MIUNE_EXAMPLE_UI_ONLY
#include "main.cpp"

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"

using namespace miune;

namespace {

// Minimal test framework (same shape as dsl_tests.cpp / effect_tests.cpp).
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

// ---- tree walking (mirrors tests/dsl_tests.cpp) --------------------------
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

int countNodes(Node& root, NodeKind kind) {
    int count = 0;
    walkTree(root, [&](Node& n) {
        if (n.kind == kind) ++count;
        return false;
    });
    return count;
}

// Real mouse path: press + release on a node's bounds (like WM_LBUTTONDOWN /
// WM_LBUTTONUP followed by the WM_PAINT that recomposes).
void clickNode(Composer& comp, Node& n) {
    const int cx = n.bounds.x + n.bounds.w / 2;
    const int cy = n.bounds.y + n.bounds.h / 2;
    comp.handleMouseDown(cx, cy);
    comp.handleMouseUp(cx, cy);
}

// Press, let a recomposition happen WHILE held, then release — the case the
// "keep pressed node across recompositions" logic was built for.
void pressRecomposeRelease(Composer& comp, Node& n) {
    const int cx = n.bounds.x + n.bounds.w / 2;
    const int cy = n.bounds.y + n.bounds.h / 2;
    comp.handleMouseDown(cx, cy);
    comp.update();
    comp.handleMouseUp(cx, cy);
}

} // namespace

// ---------------------------------------------------------------------------
// Regression: a node destroyed by reconciliation while it is pressed must not
// leave a dangling pressedNode_. Releasing afterwards must not touch freed
// memory (use-after-free) and must not fire the click of a button that no
// longer exists.
// ---------------------------------------------------------------------------
static void test_pressed_node_removed() {
    HeadlessCanvas cv;
    State<bool> show = mutableStateOf(true);
    State<int> clicks = mutableStateOf(0);
    Composer comp(elementRoot([show, clicks]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth(),
            If(show, Button("go", Modifier{}.clickable(
                           [clicks]() mutable { clicks = clicks + 1; }))),
            Text("tail"));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    CHECK(comp.rootNode() != nullptr);
    Node* b = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(b != nullptr);
    if (!b) return;
    const int cx = b->bounds.x + b->bounds.w / 2;
    const int cy = b->bounds.y + b->bounds.h / 2;
    comp.handleMouseDown(cx, cy);   // press the button
    show = false;                   // the button's subtree is removed
    comp.update();                  // reconciliation destroys the button node
    CHECK((int)clicks == 0);        // nothing fired yet
    comp.handleMouseUp(cx, cy);     // must not touch freed memory
    CHECK((int)clicks == 0);        // and the click must not fire
    // Sanity: restoring the button restores normal interaction.
    show = true;
    comp.update();
    Node* b2 = findNode(*comp.rootNode(), NodeKind::Button);
    CHECK(b2 != nullptr);
    if (!b2) return;
    clickNode(comp, *b2);
    CHECK((int)clicks == 1);
}

// ---------------------------------------------------------------------------
// Error boundary: a composable that throws must not escape update() (which
// would kill the host message loop). The error is reported through the error
// handler, the previous committed tree stays on screen, and the group
// recovers once the throwing condition clears.
// ---------------------------------------------------------------------------
static void test_composable_error_boundary() {
    HeadlessCanvas cv;
    State<int> mode = mutableStateOf(0);
    std::vector<std::string> errors;
    Composer comp(elementRoot([mode]() -> Element {
        if (mode == 1) throw std::runtime_error("boom-in-composable");
        return Column(Text("fine"));
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    CHECK(errors.empty());
    CHECK(comp.rootNode() != nullptr);
    mode = 1;
    comp.update();                        // must NOT throw; error reported
    CHECK(errors.size() >= 1);
    CHECK(errors[0].find("boom-in-composable") != std::string::npos);
    CHECK(comp.rootNode() != nullptr);    // previous tree still intact
    mode = 0;
    comp.update();                        // recovers
    CHECK(comp.rootNode() != nullptr);
    const size_t before = errors.size();
    comp.update();                        // and no new errors afterwards
    CHECK(errors.size() == before);
}

int main() {
    test_pressed_node_removed();
    test_composable_error_boundary();
    if (g_runner.failed > 0) {
        std::printf("Robustness regression tests: %d passed, %d failed\n",
                    g_runner.passed, g_runner.failed);
        return 1;
    }
    std::printf("robustness regressions ok (%d checks)\n", g_runner.passed);

    HeadlessCanvas cv;
    Composer comp(elementRoot(MiuneApp));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(860, 800);
    comp.update();

    // Sanity: the demo root built, has all the widget types.
    if (!comp.rootNode() || countNodes(*comp.rootNode(), NodeKind::Button) < 3) {
        std::printf("FAIL: demo root did not materialize correctly\n");
        return 1;
    }

    long long now = 0;
    int toggles = 0;
    int buttonClicks = 0;
    int boxClicks = 0;
    bool dark = false;

    // Drive exactly like the app loop: each "frame" = runEffects (WM_TIMER /
    // WM_PAINT) + update (WM_PAINT), with real mouse events interleaved.
    for (int frame = 0; frame < 40000; ++frame) {
        now += 25;                       // 25 ms ≈ one host tick
        comp.runEffects(now);
        comp.update();

        if (frame == 10) {               // enable dark mode via the switch
            if (Node* sw = findNode(*comp.rootNode(), NodeKind::Switch)) {
                clickNode(comp, *sw);
                ++toggles;
                dark = !dark;
            }
        }

        if (frame >= 10 && frame % 3 == 0) {   // mash the counter buttons
            Node* b = findNode(*comp.rootNode(), NodeKind::Button);
            if (b) clickNode(comp, *b);
            ++buttonClicks;
        }

        if (frame >= 10 && frame % 11 == 0) {  // click a list item (Box)
            Node* b = findNode(*comp.rootNode(), NodeKind::Box);
            if (b) clickNode(comp, *b);
            ++boxClicks;
        }

        if (frame >= 10 && frame % 97 == 0) {  // press-hold-across-recompose
            Node* b = findNode(*comp.rootNode(), NodeKind::Button);
            if (b) pressRecomposeRelease(comp, *b);
            ++buttonClicks;
        }

        if (frame % 8000 == 7999) {            // toggle dark back and forth
            if (Node* sw = findNode(*comp.rootNode(), NodeKind::Switch)) {
                clickNode(comp, *sw);
                ++toggles;
                dark = !dark;
            }
        }
    }

    // Verify the tree is still coherent and re-renders without crashing.
    comp.update();
    if (!comp.rootNode() || countNodes(*comp.rootNode(), NodeKind::Button) < 3) {
        std::printf("FAIL: root node lost or tree corrupted\n");
        return 1;
    }
    std::printf("ok: dark-crash repro survived 40000 frames "
                "(toggles=%d buttonClicks=%d boxClicks=%d)\n",
                toggles, buttonClicks, boxClicks);
    return 0;
}
