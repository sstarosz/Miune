// Miune — headless tests for text input (TextField widget + focus).
//
// Drives the real input path (handleMouseDown / handleText / handleKeyDown)
// against a State<std::string>-controlled field:
//   - typing inserts at the caret and writes the State
//   - backspace / delete / arrows / home / end edit correctly
//   - UTF-8: caret moves and edits stay on codepoint boundaries
//   - click-to-focus + caret placement; clicking elsewhere defocuses
//   - recomposition preserves the caret and focus (node reuse)
//   - Escape clears focus; typing without focus is a no-op
//   - external writes are reflected (and stale carets clamp safely)

#include <cmath>
#include <cstdio>
#include <string>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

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

// Mimics a real canvas for EMPTY text: D2D's measureText returns {0,0} for an
// empty string (no layout is created), which made an empty TextField collapse
// to a thin strip until the first character was typed.
struct ZeroHeightCanvas : Canvas {
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return text.empty() ? Size{0, 0}
                            : Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
};

// Proportional-fractional canvas: per-character advances are fractional (like
// a real font) and measureText rounds only the TOTAL — exactly what D2D's
// layout metrics do. A caret computed by summing per-character ceil'd widths
// drifts; a single prefix layout matches. fillRect ops are logged so the
// drawn caret's x can be asserted.
struct ProportionalCanvas : Canvas {
    std::vector<std::string> ops;
    void beginFrame() override {}
    void endFrame() override {}
    static float advance(char c) {
        switch (c) {
            case 'i':
            case 'l':
                return 4.4f;
            case 'W':
            case 'M':
                return 14.3f;
            case ' ':
                return 4.7f;
            default:
                return 8.6f;
        }
    }
    Size measureText(std::string_view text, const Font&) override {
        float w = 0.f;
        for (char c : text) w += advance(c);
        return Size{static_cast<int>(std::ceil(w)), 14};
    }
    void pushClip(const Rect&) override {}
    void popClip() override {}
    void fillRect(const Rect& r, Color c) override {
        ops.push_back("fillRect " + std::to_string(r.x) + "," +
                      std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
                      std::to_string(r.h) + " #" + hex(c));
    }
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
    static std::string hex(Color c) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%02X%02X%02X", c.r, c.g, c.b);
        return buf;
    }
};

// ---------------------------------------------------------------------------
// Tree walking helpers (same as dsl_tests.cpp)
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

Node* findField(Node& root) {
    Node* found = nullptr;
    walkTree(root, [&](Node& n) {
        if (n.kind == NodeKind::TextField) {
            found = &n;
            return true;
        }
        return false;
    });
    return found;
}

// Click the center of a node (real input path).
void clickNode(Composer& comp, Node& n) {
    comp.handleMouseDown(n.bounds.x + n.bounds.w / 2,
                         n.bounds.y + n.bounds.h / 2);
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_typing_updates_state_and_caret() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    CHECK(f != nullptr);
    if (!f) return;
    clickNode(comp, *f);
    comp.update();
    CHECK(comp.focusedNode() == f);
    comp.handleText("hi");
    CHECK(v.value() == "hi");
    CHECK(static_cast<TextFieldNode*>(f)->caret == 2);
    comp.update();
    // The field node is reused — caret survives recomposition.
    CHECK(static_cast<TextFieldNode*>(f)->caret == 2);
    std::printf("ok: typing updates state + caret\n");
}

static void test_edit_keys() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    clickNode(comp, *f);
    comp.handleText("hello");
    auto* tf = static_cast<TextFieldNode*>(f);
    CHECK(tf->caret == 5);

    comp.handleKeyDown(Key::Left);
    comp.handleKeyDown(Key::Left);
    CHECK(tf->caret == 3);
    comp.handleKeyDown(Key::Backspace);      // removes 'l' before the caret
    CHECK(v.value() == "helo");
    CHECK(tf->caret == 2);
    comp.handleKeyDown(Key::Right);
    CHECK(tf->caret == 3);
    comp.handleKeyDown(Key::Delete);         // removes 'o' after the caret
    CHECK(v.value() == "hel");
    CHECK(tf->caret == 3);
    comp.handleKeyDown(Key::Home);
    CHECK(tf->caret == 0);
    comp.handleKeyDown(Key::End);
    CHECK(tf->caret == 3);
    comp.handleText("!");
    CHECK(v.value() == "hel!");
    std::printf("ok: backspace/delete/arrows/home/end\n");
}

static void test_utf8_editing() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    clickNode(comp, *f);
    auto* tf = static_cast<TextFieldNode*>(f);

    comp.handleText("h\xC3\xA9llo");   // "héllo" — é is 2 UTF-8 bytes
    CHECK(v.value() == "h\xC3\xA9llo");
    CHECK(tf->caret == 6);             // byte index at the end

    comp.handleKeyDown(Key::Backspace);   // removes 'o'
    CHECK(v.value() == "h\xC3\xA9ll");
    CHECK(tf->caret == 5);
    comp.handleKeyDown(Key::Left);
    comp.handleKeyDown(Key::Left);
    CHECK(tf->caret == 3);                // after 'é', before the first 'l'
    comp.handleKeyDown(Key::Backspace);   // removes the whole 'é' codepoint
    CHECK(v.value() == "hll");
    CHECK(tf->caret == 1);
    comp.handleKeyDown(Key::Left);
    CHECK(tf->caret == 0);
    comp.handleKeyDown(Key::Right);
    CHECK(tf->caret == 1);
    std::printf("ok: UTF-8 caret + editing on codepoint boundaries\n");
}

static void test_click_focus_and_defocus() {
    HeadlessCanvas cv;
    State<std::string> a = State(std::string(""));
    State<std::string> b = State(std::string(""));
    Composer comp(elementRoot([a, b]() -> Element {
        return Column(Modifier{}.padding(16), TextField(a), Spacer(Modifier{}.size(0, 8)),
                      TextField(b), Text("plain"));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    std::vector<Node*> fields;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextField) fields.push_back(&n);
        return false;
    });
    CHECK(fields.size() == 2);
    if (fields.size() != 2) return;

    clickNode(comp, *fields[0]);
    comp.update();
    CHECK(comp.focusedNode() == fields[0]);
    comp.handleText("x");
    CHECK(a.value() == "x");
    CHECK(b.value() == "");

    // Clicking a non-focusable node drops focus; typing becomes a no-op.
    comp.handleMouseDown(300, 190);
    CHECK(comp.focusedNode() == nullptr);
    comp.handleText("y");
    CHECK(a.value() == "x");
    CHECK(b.value() == "");

    clickNode(comp, *fields[1]);
    comp.update();
    CHECK(comp.focusedNode() == fields[1]);
    comp.handleText("z");
    CHECK(a.value() == "x");
    CHECK(b.value() == "z");
    std::printf("ok: click-to-focus + defocus\n");
}

static void test_caret_placement_by_click() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *f);
    comp.update();
    comp.handleText("abc");
    // Text starts at bounds.x + padding(16) + internal pad(6). Raster metrics:
    // 7 px per char. Click just past 'a' (offset 7) → caret 1.
    const int textX = tf->bounds.x + tf->mod.padLeft() + TextFieldNode::kPadH;
    comp.handleMouseDown(textX + 7, tf->bounds.y + tf->bounds.h / 2);
    CHECK(tf->caret == 1);
    comp.handleText("X");
    CHECK(v.value() == "aXbc");
    CHECK(tf->caret == 2);
    // Click just past 'b' (offset 21) → caret 3 (before 'c').
    comp.handleMouseDown(textX + 21, tf->bounds.y + tf->bounds.h / 2);
    CHECK(tf->caret == 3);
    comp.handleText("Z");
    CHECK(v.value() == "aXbZc");
    std::printf("ok: caret placement by click\n");
}

static void test_recomposition_preserves_caret_and_focus() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    State<int> tick = State(0);
    Composer comp(elementRoot([v, tick]() -> Element {
        return Column(
            Modifier{}.padding(16),
            TextField(v),
            Text("tick=" + std::to_string(tick)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    clickNode(comp, *f);
    comp.handleText("ab");
    auto* tf = static_cast<TextFieldNode*>(f);
    CHECK(tf->caret == 2);

    // An unrelated write recomposes the section; the field node is reused,
    // so caret and focus survive.
    tick = 1;
    comp.update();
    CHECK(comp.focusedNode() == f);
    CHECK(static_cast<TextFieldNode*>(f)->caret == 2);
    comp.handleText("c");
    CHECK(v.value() == "abc");
    CHECK(tf->caret == 3);
    std::printf("ok: recomposition preserves caret + focus\n");
}

static void test_escape_clears_focus() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    clickNode(comp, *f);
    comp.update();
    CHECK(comp.focusedNode() != nullptr);
    comp.handleKeyDown(Key::Escape);
    CHECK(comp.focusedNode() == nullptr);
    comp.handleText("x");
    CHECK(v.value() == "");   // typing without focus is ignored
    std::printf("ok: Escape clears focus, typing without focus is a no-op\n");
}

static void test_external_write_and_caret_clamp() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    clickNode(comp, *f);
    comp.handleText("abcdef");
    auto* tf = static_cast<TextFieldNode*>(f);
    CHECK(tf->caret == 6);

    // External write shrinks the text; a stale caret clamps on the next edit.
    v = "xy";
    comp.update();
    comp.handleText("z");
    CHECK(v.value() == "xyz");
    CHECK(tf->caret == 3);
    std::printf("ok: external writes reflected + stale caret clamps\n");
}

// The drawn caret's x must track the real text advance: after typing —
// including a space — the caret sits exactly one prefix-width past the text
// start. (Regression: the caret used to be computed by summing per-character
// rounded widths, drifting progressively past the glyphs with proportional
// fonts, so the caret appeared not to move and floated past the last char.)
static void test_caret_x_tracks_text_advance() {
    ProportionalCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *tf);
    comp.update();

    auto caretX = [&]() {
        for (const auto& op : cv.ops) {
            if (op.rfind("fillRect", 0) == 0 &&
                op.find("#0067C0") != std::string::npos)
                return std::atoi(op.c_str() + 9);   // "fillRect " is 9 chars
        }
        return -1;
    };
    const int textX = tf->bounds.x + tf->mod.padLeft() + TextFieldNode::kPadH;

    comp.handleText("Wi");   // advances 14.3 + 4.4 = 18.7 → prefix 19 px
    comp.update();
    cv.ops.clear();
    comp.draw(cv);
    CHECK(caretX() == textX + cv.measureText("Wi", Font{}).w);

    // A space must move the caret by the space's own advance.
    comp.handleText(" ");
    comp.update();
    cv.ops.clear();
    comp.draw(cv);
    CHECK(caretX() == textX + cv.measureText("Wi ", Font{}).w);
    CHECK(v.value() == "Wi ");
    std::printf("ok: caret x tracks the real text advance (incl. space)\n");
}

// Click-to-place must use the same real metrics as drawing (regression: in
// the windowed app the composer measured with a 7px/char fallback, so clicks
// landed in the wrong place).
static void test_click_placement_uses_real_metrics() {
    ProportionalCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *tf);
    comp.update();
    comp.handleText("Wi");
    comp.update();
    const int textX = tf->bounds.x + tf->mod.padLeft() + TextFieldNode::kPadH;
    const int y = tf->bounds.y + tf->bounds.h / 2;
    // Click exactly one 'W'-width in → the W|i boundary (caret 1).
    comp.handleMouseDown(textX + cv.measureText("W", Font{}).w, y);
    CHECK(tf->caret == 1);
    comp.handleText("X");
    CHECK(v.value() == "WXi");
    std::printf("ok: click placement uses real metrics\n");
}

} // namespace

// An empty field must measure its full line height even when the canvas
// reports {0,0} for empty text (D2D behavior) — no thin strip before the
// first character is typed.
static void test_empty_field_min_height() {
    ZeroHeightCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    CHECK(f != nullptr);
    if (!f) return;
    // Line height (14) + the field's internal vertical padding.
    CHECK(f->measuredSize.h >= 14 + 2 * TextFieldNode::kPadV);
    // And typing the first character must NOT change the field's height.
    clickNode(comp, *f);
    comp.handleText("x");
    comp.update();
    Node* f2 = findField(*comp.rootNode());
    CHECK(f2 != nullptr);
    if (f2) CHECK(f2->measuredSize.h == f->measuredSize.h);
    std::printf("ok: empty field keeps full height\n");
}

// Dragging selects the range between the press point and the pointer; the
// next edit (typing / backspace) acts on the whole selection.
static void test_drag_selects() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("abcdef");
    comp.update();
    const int textX = tf->bounds.x + tf->mod.padLeft() + TextFieldNode::kPadH;
    const int y = tf->bounds.y + tf->bounds.h / 2;

    // Press at the start, drag two characters right (7 px/char).
    comp.handleMouseDown(textX, y);
    comp.handleMouseMove(textX + 14, y);
    CHECK(tf->hasSelection());
    CHECK(tf->selStart() == 0 && tf->selEnd() == 2);

    // Typing replaces the selection.
    comp.handleText("X");
    CHECK(v.value() == "Xcdef");
    CHECK(!tf->hasSelection());
    CHECK(tf->caret == 1);

    // Select again, then Backspace removes the whole selection.
    comp.handleMouseDown(textX + 7, y);          // caret 1 (after 'X')
    comp.handleMouseMove(textX + 28, y);         // caret 4
    CHECK(tf->selStart() == 1 && tf->selEnd() == 4);
    comp.handleKeyDown(Key::Backspace);
    CHECK(v.value() == "Xf");
    CHECK(!tf->hasSelection());
    std::printf("ok: drag selects; typing/backspace replace the selection\n");
}

// Shift+arrows extend the selection; a plain click collapses it; Ctrl+A
// selects everything.
static void test_shift_arrows_and_select_all() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("hello");
    comp.update();

    comp.handleKeyDown(Key::Home);                       // caret 0
    comp.handleKeyDown(Key::Right, Mods::Shift);       // select "h"
    comp.handleKeyDown(Key::Right, Mods::Shift);       // select "he"
    CHECK(tf->selStart() == 0 && tf->selEnd() == 2);
    comp.handleKeyDown(Key::Backspace);                  // delete the selection
    CHECK(v.value() == "llo");
    CHECK(!tf->hasSelection());

    comp.handleKeyDown(Key::A, Mods::Ctrl);            // select all
    CHECK(tf->selStart() == 0 && tf->selEnd() == 3);
    comp.handleText("z");                                // replace all
    CHECK(v.value() == "z");

    // A plain click collapses the selection to a caret.
    comp.handleKeyDown(Key::Home);
    comp.handleKeyDown(Key::Right, Mods::Shift);       // select "z"
    CHECK(tf->hasSelection());
    const int textX = tf->bounds.x + tf->mod.padLeft() + TextFieldNode::kPadH;
    comp.handleMouseDown(textX + 7, tf->bounds.y + tf->bounds.h / 2);  // caret 1
    CHECK(!tf->hasSelection());
    CHECK(tf->caret == 1);
    std::printf("ok: shift+arrows extend, Ctrl+A selects all, click collapses\n");
}

// Polish-keyboard standard: Ctrl+A IS select-all, and AltGr+a types ą —
// the two must not collide. Windows reports AltGr as Ctrl+Alt, so the
// pipeline must tell them apart: Ctrl shortcuts fire only when Alt is NOT
// held (AltGr = character input, delivered by WM_CHAR). Otherwise AltGr+a
// would select everything and the following WM_CHAR would replace the whole
// field with the character (the field appears wiped).
static void test_altgr_does_not_select_all() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextField(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 120);
    comp.update();
    Node* f = findField(*comp.rootNode());
    if (!f) return;
    auto* tf = static_cast<TextFieldNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("hello");
    CHECK(v.value() == "hello");

    // AltGr+a = Ctrl+Alt + VK_A: character input, must NOT select all.
    comp.handleKeyDown(Key::A, Mods::Ctrl | Mods::Alt);
    CHECK(!tf->hasSelection());
    comp.handleText("\xC4\x85");            // ą (2-byte UTF-8)
    CHECK(v.value() == "hello\xC4\x85");      // appended, not replacing
    CHECK(tf->caret == 7);                  // 5 ASCII + 2 bytes

    // Genuine Ctrl+A (no Alt): select-all still works, per the Polish
    // standard, even with multibyte text present.
    comp.handleKeyDown(Key::A, Mods::Ctrl);
    CHECK(tf->selStart() == 0 && tf->selEnd() == (int)v.value().size());
    comp.handleText("\xC4\x84");            // Ą replaces the selection
    CHECK(v.value() == "\xC4\x84");
    CHECK(!tf->hasSelection());
    std::printf("ok: Polish standard — Ctrl+A selects, AltGr+a types ą\n");
}

// ---------------------------------------------------------------------------
// TextArea (multi-line) tests. Raster metrics: 7 px/char, line height 14.
// ---------------------------------------------------------------------------

// Wrapping: 6 chars per line at 44 px of content width; "aaaaaa bbbb" wraps
// into "aaaaaa " / "bbbb".
static void test_textarea_wraps() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v, Modifier{}.width(60)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    CHECK(f != nullptr);
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("aaaaaa bbbb");
    comp.update();
    CHECK(tf->lines.size() == 2);
    if (tf->lines.size() == 2) {
        // The space at the edge stays with the word before it.
        CHECK(tf->lines[0].begin == 0 && tf->lines[0].end == 7);
        CHECK(tf->lines[1].begin == 7 && tf->lines[1].end == 11);
    }
    std::printf("ok: TextArea wraps words to the content width\n");
}

// A word that ends right at the edge keeps the space after it, so the next line
// starts with a word.
static void test_textarea_space_at_the_edge() {
    HeadlessCanvas cv; // 7 px per character
    State<std::string> value("aaaaa bbbbb ccccc");
    Composer comp(elementRoot([value]() -> Element {
        return TextArea(value, Modifier{}.width(5 * 7 + 2 * TextAreaNode::kPadH));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 200);
    comp.update();
    const TextAreaNode* area = nullptr;
    walkTree(*comp.rootNode(), [&](Node& node) {
        if (node.kind == NodeKind::TextArea) {
            area = static_cast<const TextAreaNode*>(&node);
        }
        return area != nullptr;
    });
    CHECK(area && area->lines.size() == 3);
    if (!area || area->lines.size() != 3) {
        return;
    }
    CHECK(area->lines[0].begin == 0 && area->lines[0].end == 6);
    CHECK(area->lines[1].begin == 6 && area->lines[1].end == 12);
    CHECK(area->lines[2].begin == 12 && area->lines[2].end == 17);
    std::printf("ok: a wrapped TextArea line starts with a word\n");
}

// Enter inserts a newline and moves the caret to the next line.
static void test_textarea_enter() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("ab");
    comp.handleKeyDown(Key::Enter);
    comp.handleText("cd");
    CHECK(v.value() == "ab\ncd");
    CHECK(tf->caret == 5);          // 2 + '\n' + 2
    comp.update();
    CHECK(tf->caretLine() == 1);    // on the second line
    std::printf("ok: TextArea Enter inserts a newline\n");
}

// Up/Down move the caret between lines keeping the horizontal position.
static void test_textarea_up_down() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("aaaa\nbbbb");
    comp.update();
    CHECK(tf->caret == 9);
    comp.handleKeyDown(Key::Up);
    CHECK(tf->caret == 4);          // end of "aaaa" (same x, clamped)
    comp.handleKeyDown(Key::Down);
    CHECK(tf->caret == 9);          // back at the end of "bbbb"
    std::printf("ok: TextArea Up/Down move between lines\n");
}

// Home/End are line-aware.
static void test_textarea_home_end() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("abcd\nef");
    comp.update();
    comp.handleKeyDown(Key::Home);        // caret 9 → line 1 start (5)
    CHECK(tf->caret == 5);
    comp.handleKeyDown(Key::End);         // line 1 end (7)
    CHECK(tf->caret == 7);
    comp.handleKeyDown(Key::Left);        // line 1 end - 1 (6)
    CHECK(tf->caret == 6);
    comp.handleKeyDown(Key::End);         // still line 1
    CHECK(tf->caret == 7);
    std::printf("ok: TextArea Home/End are line-aware\n");
}

// Clicking on a specific line places the caret there; dragging selects
// across lines.
static void test_textarea_click_and_drag_lines() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("aaaa\nbbbb");
    comp.update();
    // Click at the start of line 1 (x inside the first char).
    const int y1 = tf->bounds.y + tf->mod.padTop() + TextAreaNode::kPadV + 7;
    comp.handleMouseDown(tf->bounds.x + 1, y1);
    CHECK(tf->caret == 0);
    // Drag to the end of line 2 selects across the newline.
    const int y2 = tf->bounds.y + tf->mod.padTop() + TextAreaNode::kPadV +
                   tf->lineHeight + 7;
    comp.handleMouseMove(tf->bounds.x + 60, y2);
    CHECK(tf->hasSelection());
    CHECK(tf->selStart() == 0 && tf->selEnd() == 9);
    // Typing replaces the cross-line selection (including the '\n').
    comp.handleText("X");
    CHECK(v.value() == "X");
    std::printf("ok: TextArea click-to-line + drag selects across lines\n");
}

// Backspace at the start of a line joins it with the previous one.
static void test_textarea_backspace_joins_lines() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16), TextArea(v));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    comp.handleText("ab\ncd");
    comp.update();
    comp.handleKeyDown(Key::Home);        // line 2 start (3, after '\n')
    CHECK(tf->caret == 3);
    comp.handleKeyDown(Key::Backspace);   // removes the '\n'
    CHECK(v.value() == "abcd");
    CHECK(tf->caret == 2);
    std::printf("ok: TextArea Backspace joins lines\n");
}

// The byte index where a wrapped line ends is also where the next one starts:
// the caret is on the line it was moved to, and never stays there for good.
static void test_textarea_moves_over_wrapped_lines() {
    // 5 characters to a line: "aaa ", "bbb ", "ccc".
    State<std::string> value("aaa bbb ccc");
    test::Scene scene(elementRoot([value]() -> Element {
        return TextArea(value, Modifier{}.width(5 * 7 + 2 * TextAreaNode::kPadH));
    }));
    const auto area = [&] {
        return static_cast<const TextAreaNode*>(scene.nodes(NodeKind::TextArea).front());
    };
    const auto isAt = [&](int line, int caret) {
        scene.frame();
        return area()->caretLine() == line && area()->caret == caret;
    };
    const auto press = [&](Key key, Mods mods = Mods::None) {
        scene.composer.handleKeyDown(key, mods);
    };
    const int left = area()->bounds.x + TextAreaNode::kPadH;
    const int top = area()->bounds.y + TextAreaNode::kPadV + 7;
    CHECK(area()->lines.size() == 3);

    scene.click(left, top);
    CHECK(isAt(0, 0));
    press(Key::Down);
    CHECK(isAt(1, 4));
    press(Key::Down);
    CHECK(isAt(2, 8));
    press(Key::Up);
    CHECK(isAt(1, 4));
    press(Key::End);
    CHECK(isAt(1, 8));
    press(Key::End); // again: stays
    CHECK(isAt(1, 8));
    press(Key::Home);
    CHECK(isAt(1, 4));
    press(Key::Up);
    press(Key::End);
    CHECK(isAt(0, 4));
    press(Key::Down); // along the line ends
    CHECK(isAt(1, 8));
    press(Key::Right);
    press(Key::Left);
    CHECK(isAt(2, 8));

    scene.click(left, top + 14); // the start of the second line
    CHECK(isAt(1, 4));
    scene.click(left + 5 * 7, top); // past the end of the first
    CHECK(isAt(0, 4));
    scene.composer.handleText("x"); // "aaa ", "xbbb ", "ccc"
    CHECK(value.value() == "aaa xbbb ccc" && isAt(1, 5));

    press(Key::Home);
    press(Key::Down, Mods::Shift); // selects the whole line
    CHECK(isAt(2, 9) && area()->selStart() == 4 && area()->selEnd() == 9);

    value = std::string("a"); // a click before the next layout
    scene.click(left + 5 * 7, top + 28);
    CHECK(area()->caret == 1);
    std::printf("ok: TextArea moves the caret over wrapped lines\n");
}

// A height-constrained TextArea scrolls to keep the caret visible.
static void test_textarea_scroll() {
    HeadlessCanvas cv;
    State<std::string> v = State(std::string(""));
    Composer comp(elementRoot([v]() -> Element {
        return Column(Modifier{}.padding(16),
                      TextArea(v, Modifier{}.width(300).height(60)));
    }));
    comp.setMeasureCanvas(&cv);
    comp.setViewport(400, 400);
    comp.update();
    Node* f = nullptr;
    walkTree(*comp.rootNode(), [&](Node& n) {
        if (n.kind == NodeKind::TextArea) {
            f = &n;
            return true;
        }
        return false;
    });
    if (!f) return;
    auto* tf = static_cast<TextAreaNode*>(f);
    clickNode(comp, *tf);
    std::string many;
    for (int i = 0; i < 8; ++i) many += "line" + std::to_string(i) + "\n";
    comp.handleText(many);
    comp.update();
    CHECK(tf->lines.size() == 9);         // 8 lines + trailing empty line
    CHECK(tf->caret == (int)many.size());
    comp.draw(cv);                        // draw adjusts scrollY to the caret
    CHECK(tf->scrollY > 0);
    // Home lands on the trailing empty line (still the end) → still scrolled.
    comp.handleKeyDown(Key::Home);
    comp.draw(cv);
    CHECK(tf->scrollY > 0);
    // Moving the caret up to the first line un-scrolls to the top.
    for (int i = 0; i < 9; ++i) comp.handleKeyDown(Key::Up);
    CHECK(tf->caret == 0);
    comp.draw(cv);
    CHECK(tf->scrollY == 0);
    std::printf("ok: TextArea scrolls to keep the caret visible\n");
}

// The app replaces the text while part of it is selected: the caret and the
// selection shrink to the new text, on whole characters.
template <typename FieldNode>
static void replaceSelected(NodeKind kind, auto&& field) {
    const auto selectedThenReplaced = [&](const std::string& replacement, auto&& then) {
        State<std::string> value{std::string()};
        test::Scene scene(elementRoot([&field, value]() -> Element { return field(value); }));
        const auto node = [&] {
            return static_cast<const FieldNode*>(scene.nodes(kind).front());
        };
        scene.composer.handleKeyDown(Key::Tab);
        scene.composer.handleText("hello");
        scene.composer.handleKeyDown(Key::Home);
        for (int i = 0; i < 4; ++i) {
            scene.composer.handleKeyDown(Key::Right);
        }
        scene.composer.handleKeyDown(Key::Home, Mods::Shift);
        scene.composer.handleKeyDown(Key::Right, Mods::Shift);
        scene.frame();
        CHECK(node()->selStart() == 1 && node()->selEnd() == 4);
        value = replacement;
        then(scene, node, value);
    };
    // The next thing that happens is a letter, a key, a frame or a drag.
    selectedThenReplaced("", [](auto& scene, auto&&, const State<std::string>& value) {
        scene.composer.handleText("x");
        CHECK(value.value() == "x");
    });
    selectedThenReplaced("", [](auto& scene, auto&&, const State<std::string>& value) {
        scene.composer.handleKeyDown(Key::Backspace);
        CHECK(value.value().empty());
    });
    selectedThenReplaced("abc", [](auto& scene, auto&& node, const State<std::string>& value) {
        scene.frame();
        CHECK(node()->selStart() == 1 && node()->selEnd() == 3);
        scene.composer.handleText("x");
        CHECK(value.value() == "ax");
    });
    // Two bytes: a selection from 1 would begin in the middle of the letter.
    selectedThenReplaced("\xC4\x85", [](auto& scene, auto&& node, const State<std::string>& value) {
        scene.frame();
        CHECK(node()->selStart() == 0 && node()->selEnd() == 2);
        scene.composer.handleText("x");
        CHECK(value.value() == "x");
    });
    selectedThenReplaced("\xC4\x85", [](auto& scene, auto&& node, const State<std::string>& value) {
        scene.composer.handleKeyDown(Key::Left, Mods::Shift);
        CHECK(node()->caret == 0);
        scene.composer.handleText("x");
        CHECK(value.value() == "x");
    });
}

static void test_text_replaced_while_selected() {
    replaceSelected<TextFieldNode>(NodeKind::TextField,
                                   [](State<std::string> value) { return TextField(value); });
    replaceSelected<TextAreaNode>(NodeKind::TextArea,
                                  [](State<std::string> value) { return TextArea(value); });
    std::printf("ok: the selection shrinks to a text the app replaces\n");
}

// Text that is not UTF-8, such as one cut off in the middle of its last
// character, is still edited within its bytes.
static void test_text_that_is_not_utf8() {
    const std::string cut = "a\xC4";
    CHECK(utf8NextBoundary(cut, 1) == cut.size());
    CHECK(utf8NextBoundary("\x80\x80z", 1) == 2); // onwards, never back to 1
    CHECK(utf8Floor("a\xC4\x85z", 2) == 1);
    CHECK(utf8Floor("a\xC4\x85z", 3) == 3);
    CHECK(utf8Floor("a\xC4\x85z", 9) == 4);
    State<std::string> value(cut);
    test::Scene scene(elementRoot([value]() -> Element { return TextField(value); }));
    scene.composer.handleKeyDown(Key::Tab);
    scene.composer.handleKeyDown(Key::Home);
    scene.composer.handleKeyDown(Key::Right);
    scene.composer.handleKeyDown(Key::Delete);
    CHECK(value.value() == "a");
    std::printf("ok: text that is not UTF-8 is edited within its bytes\n");
}

// A long line is wrapped where measuring it character by character says, with a
// few measurements for each line of the result.
static void test_textarea_long_line() {
    struct CountingCanvas : ProportionalCanvas {
        int measured = 0;
        Size measureText(std::string_view text, const Font& font) override {
            ++measured;
            return ProportionalCanvas::measureText(text, font);
        }
    } canvas;
    Composer composer(elementRoot([] { return Text(""); }));
    composer.setMeasureCanvas(&canvas);
    TextAreaNode area(Modifier{}, State<std::string>(std::string()));

    std::string text;
    for (int word = 0; word < 400; ++word) {
        text += std::string(static_cast<size_t>(word * 7 % 11 + 1), word % 3 == 0 ? 'i' : 'W');
        text += word % 5 == 0 ? "\u0119\u20AC\U0001F600 " : " ";
    }
    for (const int width : {1, 30, 95, 300, 1000, 1 << 28}) {
        for (size_t start = 0; start < text.size(); start = utf8NextBoundary(text, start) + 40) {
            while (utf8IsContinuation(static_cast<uint8_t>(text[start]))) {
                ++start;
            }
            size_t expected = start;
            while (expected < text.size()) {
                const size_t next = utf8NextBoundary(text, expected);
                const auto prefix = std::string_view(text).substr(start, next - start);
                if (canvas.measureText(prefix, area.font).w > width) {
                    break;
                }
                expected = next;
            }
            CHECK(area.longestFit(composer, text, start, text.size(), width) == expected);
        }
    }

    canvas.measured = 0;
    area.relayout(composer, text, 300);
    CHECK(area.lines.size() > 20);
    CHECK(canvas.measured < static_cast<int>(area.lines.size()) * 16);
    std::printf("ok: TextArea wraps a long line with few measurements\n");
}

int main() {
    test_typing_updates_state_and_caret();
    test_edit_keys();
    test_utf8_editing();
    test_click_focus_and_defocus();
    test_caret_placement_by_click();
    test_recomposition_preserves_caret_and_focus();
    test_escape_clears_focus();
    test_external_write_and_caret_clamp();
    test_caret_x_tracks_text_advance();
    test_click_placement_uses_real_metrics();
    test_empty_field_min_height();
    test_drag_selects();
    test_shift_arrows_and_select_all();
    test_altgr_does_not_select_all();
    test_textarea_wraps();
    test_textarea_space_at_the_edge();
    test_textarea_enter();
    test_textarea_up_down();
    test_textarea_home_end();
    test_textarea_moves_over_wrapped_lines();
    test_textarea_click_and_drag_lines();
    test_textarea_backspace_joins_lines();
    test_textarea_scroll();
    test_text_replaced_while_selected();
    test_text_that_is_not_utf8();
    test_textarea_long_line();
    std::printf("Text tests: %d passed, %d failed\n", g_runner.passed,
                g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
