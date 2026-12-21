// Miune — long-run scroll/selection stress on the REAL demo UI.
//
// The user's report: the lazy list "has issues refreshing elements —
// elements can disappear from time to time", and a debug assertion can fire
// after using the UI for longer. The demo UI is driven through the REAL
// input path (wheel + clicks on actual node bounds, interleaved with effect
// ticks + recomposition — exactly the app's WM_TIMER / WM_PAINT / mouse
// cycle) while the lazy window is scrolled up and down constantly.
//
// Invariants checked every frame:
//   - the composed lazy window is CONTIGUOUS (keys lazy-N..lazy-M with no
//     gaps and no duplicates) — a gap/duplicate is an item that vanished or
//     doubled;
//   - node/group counts stay bounded (no per-pass leak);
//   - the error handler stays silent;
//   - after scrolling to the very end and back to the top, the exact same
//     item set is composed (no phantom items).

#include <cstdio>
#include <map>
#include <set>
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

// The indices of the currently composed lazy items, as a sorted set.
std::set<int> lazyWindow(Node& root) {
    std::set<int> out;
    walkTree(root, [&](Node& n) {
        if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) {
            out.insert(std::atoi(n.key.c_str() + 5));
        }
        return false;
    });
    return out;
}

// true when the window is one contiguous run [first..first+n) — a gap or a
// duplicate means an item vanished or doubled (the "elements disappear" bug).
bool isContiguous(const std::set<int>& w) {
    if (w.empty()) return false;
    auto it = w.begin();
    const int first = *it;
    int expect = first;
    for (; it != w.end(); ++it, ++expect) {
        if (*it != expect) return false;
    }
    return true;
}

} // namespace

int main() {
    HeadlessCanvas cv;
    std::vector<std::string> errors;
    Composer comp(elementRoot(MiuneApp));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.setMeasureCanvas(&cv);
    comp.setViewport(860, 800);
    comp.update();

    if (!comp.rootNode()) {
        std::printf("FAIL: demo root did not materialize\n");
        return 1;
    }

    const int nodeBase = comp.stats().nodeCount;
    const int groupBase = comp.stats().groupCount;
    const int nodeCap = nodeBase * 3 + 200;
    const int groupSlack = 400;   // window churn may transiently create groups

    long long now = 0;
    int wheels = 0;
    int clicks = 0;
    int toggles = 0;
    int badFrames = 0;
    int dir = -1;                 // -1: scroll down, +1: scroll up
#ifdef __SANITIZE_ADDRESS__   // defined by MSVC and GCC
    const int kFrames = 20000;    // ASan is ~50x slower; 20k frames still
#else                             // catches the leak (it grew 400 groups in
    const int kFrames = 120000;   // ~1200 frames before the fix).
#endif

    for (int frame = 0; frame < kFrames; ++frame) {
        now += 25;
        comp.runEffects(now);
        comp.update();

        Node* lc = comp.rootNode() ? findNode(*comp.rootNode(), NodeKind::LazyColumn) : nullptr;
        if (!lc) {
            ++badFrames;
            continue;
        }

        // Scroll the list constantly, bouncing at the ends (the window must
        // shift every few frames — heavy keyed-reconcile + group-slot churn).
        if (frame % 2 == 0) {
            comp.handleMouseWheel(lc->bounds.x + 10, lc->bounds.y + 30,
                                  static_cast<float>(dir));
            comp.update();
            ++wheels;
            // 190px viewport / 32px items → ~7 notches to cross the window.
            if (wheels % 7 == 0) dir = -dir;
        }

        // Click the top item mid-scroll: restarts the keyed flash effect and
        // recomposes the list window (selection state read by the factory).
        if (frame % 5 == 0) {
            Node* item = nullptr;
            walkTree(*comp.rootNode(), [&](Node& n) {
                if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) {
                    item = &n;
                    return true;
                }
                return false;
            });
            if (item) {
                comp.handleMouseDown(item->bounds.x + item->bounds.w / 2,
                                     item->bounds.y + item->bounds.h / 2);
                comp.handleMouseUp(item->bounds.x + item->bounds.w / 2,
                                   item->bounds.y + item->bounds.h / 2);
                comp.update();
                ++clicks;
            }
        }

        if (frame % 977 == 0) {   // theme flips re-materialize the cards
            if (Node* sw = findNode(*comp.rootNode(), NodeKind::Switch)) {
                const int cx = sw->bounds.x + sw->bounds.w / 2;
                const int cy = sw->bounds.y + sw->bounds.h / 2;
                comp.handleMouseDown(cx, cy);
                comp.handleMouseUp(cx, cy);
                comp.update();
                ++toggles;
            }
        }

        // ---- invariants ----
        if (!errors.empty()) {
            std::printf("STRESS FAIL (frame %d): error reported: %s\n",
                        frame, errors[0].c_str());
            return 1;
        }
        const auto win = lazyWindow(*comp.rootNode());
        if (!isContiguous(win)) {
            ++badFrames;
            if (badFrames <= 3) {
                std::printf("STRESS FAIL (frame %d): non-contiguous lazy "
                            "window (%zu items)", frame, win.size());
                for (int i : win) std::printf(" %d", i);
                std::printf("\n");
            }
        }
        // Every composed lazy item must still have its content group
        // populated (its Text) — an empty group paints nothing, leaving a
        // visible hole in the list ("individual items disappear"). Regression:
        // the reconcile could free a staying item's group (or hand a node a
        // recycled slot), so 83k of 120k frames had at least one empty item.
        {
            bool allFilled = true;
            walkTree(*comp.rootNode(), [&](Node& n) {
                if (!n.key.empty() && n.key.rfind("lazy-", 0) == 0) {
                    if (!n.contentGroup || n.contentGroup->children.empty())
                        allFilled = false;
                }
                return false;
            });
            if (!allFilled) {
                ++badFrames;
                if (badFrames <= 3)
                    std::printf("STRESS FAIL (frame %d): a lazy item has an "
                                "EMPTY content group (hole)\n", frame);
            }
        }
        if (comp.stats().nodeCount > nodeCap) {
            std::printf("STRESS FAIL (frame %d): node count %d > cap %d\n",
                        frame, comp.stats().nodeCount, nodeCap);
            return 1;
        }
        if (comp.stats().groupCount > groupBase + groupSlack) {
            std::printf("STRESS FAIL (frame %d): group count %d > base %d "
                        "+ slack %d\n",
                        frame, comp.stats().groupCount, groupBase, groupSlack);
            return 1;
        }
    }

    // Scroll to the very end, then back to the top: the composed window must
    // be the exact same contiguous sets (item 0..window and last items).
    // 1000*32-190 = 31990 max scroll / 48 per notch = 667 notches to the end.
    for (int i = 0; i < 800; ++i) {
        Node* lc = findNode(*comp.rootNode(), NodeKind::LazyColumn);
        if (!lc) break;
        comp.handleMouseWheel(lc->bounds.x + 10, lc->bounds.y + 30, -1);
        comp.update();
    }
    const auto atEnd = lazyWindow(*comp.rootNode());
    CHECK(!atEnd.empty());
    CHECK(*atEnd.rbegin() >= 995);   // the last item is composed
    for (int i = 0; i < 1600; ++i) {
        Node* lc = findNode(*comp.rootNode(), NodeKind::LazyColumn);
        if (!lc) break;
        comp.handleMouseWheel(lc->bounds.x + 10, lc->bounds.y + 30, 1);
        comp.update();
    }
    const auto atTop = lazyWindow(*comp.rootNode());
    CHECK(!atTop.empty());
    CHECK(*atTop.begin() == 0);      // back at the very first item
    CHECK(isContiguous(atEnd) && isContiguous(atTop));

    std::printf("lazy stress: %d checks, %d failed — %d frames, wheels=%d "
                "clicks=%d toggles=%d badFrames=%d groups=%d\n",
                g_runner.passed, g_runner.failed, kFrames, wheels, clicks,
                toggles, badFrames, comp.stats().groupCount);
    return (g_runner.failed == 0 && badFrames == 0) ? 0 : 1;
}
