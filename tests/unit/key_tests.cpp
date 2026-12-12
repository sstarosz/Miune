// Miune — headless tests for key handlers: Modifier::onKey and
// Modifier::shortcut, and how the Composer routes a key press to them.

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/key.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"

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

// Texts are 7 wide per character and 14 high.
struct RecordingCanvas : Canvas {
    std::vector<std::string> texts;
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
    void drawText(std::string_view t, const Font&, Color, int, int) override {
        texts.emplace_back(t);
    }
};

struct Scene {
    RecordingCanvas cv;
    Composer comp;
    std::vector<std::string> errors;

    explicit Scene(Composer::RootFn root) : comp(std::move(root)) {
        comp.setErrorHandler([this](const std::string& e) { errors.push_back(e); });
        comp.setMeasureCanvas(&cv);
        comp.setViewport(400, 300);
        frame();
    }
    ~Scene() { CHECK(errors.empty()); }
    // One host frame: what was drawn, as " a b c", or "idle".
    std::string frame() {
        if (!comp.update()) return "idle";
        cv.texts.clear();
        comp.draw(cv);
        std::string s;
        for (const std::string& t : cv.texts) s += " " + t;
        return s;
    }
    // A key press as the host reports it.
    bool press(int key, int mods = 0, char32_t ch = 0, bool repeat = false) {
        return comp.handleKeyDown(key, mods, ch, repeat);
    }
    bool type(char c, int mods = 0) {
        // The key code of a letter is its capital; a digit or a sign its own.
        const int key = (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
        return press(key, mods, static_cast<char32_t>(c));
    }
};

constexpr int Shift = Key::ModShift, Ctrl = Key::ModCtrl, Alt = Key::ModAlt;

void test_key_codes() {
    int f5 = 0, ctrlF5 = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(Modifier{}
                          .shortcut(Key::F5, [&] { ++f5; })
                          .shortcut(Key::F5, Ctrl, [&] { ++ctrlF5; }),
                      Text("x"));
    }));
    CHECK(s.press(Key::F5));
    CHECK(f5 == 1 && ctrlF5 == 0);
    CHECK(s.press(Key::F5, Ctrl));
    CHECK(f5 == 1 && ctrlF5 == 1);
    CHECK(!s.press(Key::F5, Shift));   // mods must be exact
    CHECK(!s.press(Key::F6));
    // A held key is used but does not repeat the shortcut.
    CHECK(s.press(Key::F5, 0, 0, /*repeat=*/true));
    CHECK(f5 == 1);
    std::printf("ok: key code shortcuts\n");
}

void test_characters() {
    int plus = 0, minus = 0, save = 0, bigS = 0, at = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(Modifier{}
                          .shortcut('+', [&] { ++plus; })
                          .shortcut(U'-', [&] { ++minus; })
                          .shortcut('s', Ctrl, [&] { ++save; })
                          .shortcut('S', Ctrl | Shift, [&] { ++bigS; })
                          .shortcut('@', Ctrl, [&] { ++at; }),
                      Text("x"));
    }));
    // '+' is Shift+= on a US layout and its own key on the keypad: both type
    // '+', so both match. Shift does not count for a sign.
    CHECK(s.press(0xBB, Shift, U'+'));
    CHECK(s.press(0x6B, 0, U'+'));
    CHECK(plus == 2);
    CHECK(!s.press(0xBB, 0, U'='));
    CHECK(s.press(0xBD, 0, U'-'));
    CHECK(minus == 1);
    // A sign still needs its Ctrl and Alt.
    CHECK(!s.press(0xBB, Ctrl | Shift, U'+'));
    CHECK(s.press('2', Ctrl | Shift, U'@'));
    CHECK(at == 1);
    // Letters match either case; Shift counts.
    CHECK(s.press('S', Ctrl, U's'));
    CHECK(save == 1 && bigS == 0);
    CHECK(s.press('S', Ctrl | Shift, U'S'));
    CHECK(save == 1 && bigS == 1);
    CHECK(s.press('S', Ctrl, U'S'));   // Caps Lock on
    CHECK(save == 2);
    CHECK(!s.type('s'));               // no Ctrl
    CHECK(!s.press('S', Ctrl | Alt, U's'));
    CHECK(save == 2);
    // A key that types nothing never matches a character.
    CHECK(!s.press(Key::F1));
    std::printf("ok: character shortcuts\n");
}

void test_text_field_keeps_typing() {
    int space = 0, letters = 0, save = 0, f2 = 0;
    State<std::string> text = mutableStateOf(std::string());
    Scene s(elementRoot([&, text]() -> Element {
        return Column(Modifier{}
                          .shortcut(' ', [&] { ++space; })
                          .shortcut('a', [&] { ++letters; })
                          .shortcut('a', Ctrl | Alt, [&] { ++letters; })
                          .shortcut('s', Ctrl, [&] { ++save; })
                          .shortcut(Key::F2, [&] { ++f2; }),
                      TextField(text, Modifier{}.width(200)));
    }));
    CHECK(s.press(Key::Space, 0, U' '));   // nothing focused: a shortcut
    CHECK(space == 1);
    CHECK(s.press(Key::Tab));
    CHECK(s.comp.focusedNode() != nullptr);
    // Keys that type go to the field (the host sends their text next).
    CHECK(!s.press(Key::Space, 0, U' '));
    CHECK(!s.type('a'));
    CHECK(!s.press('A', Shift, U'A'));
    CHECK(!s.press('A', Ctrl | Alt, U'a'));   // AltGr types, e.g. Polish ą
    CHECK(space == 1 && letters == 0);
    // The rest still reach the shortcuts.
    CHECK(s.press('S', Ctrl, U's'));
    CHECK(s.press(Key::F2));
    CHECK(save == 1 && f2 == 1);
    // Editing keys stay the field's own.
    s.comp.handleText("xy");
    CHECK(s.press(Key::Backspace));
    CHECK(text.get() == "x");
    std::printf("ok: a focused text field keeps typed keys\n");
}

void test_focused_button_first() {
    int clicks = 0, space = 0, plus = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(Modifier{}
                          .shortcut(' ', [&] { ++space; })
                          .shortcut('+', [&] { ++plus; }),
                      Button("b", Modifier{}.clickable([&] { ++clicks; })));
    }));
    CHECK(s.press(Key::Tab));
    CHECK(s.press(Key::Space, 0, U' '));
    CHECK(clicks == 1 && space == 0);   // Space clicks the focused button
    CHECK(s.press(0x6B, 0, U'+'));
    CHECK(plus == 1);
    std::printf("ok: a focused button takes Space first\n");
}

void test_order() {
    std::string log;
    auto handler = [&log](const char* name, bool use) {
        return [&log, name, use](const KeyEvent& e) {
            if (e.key != 'X') return false;
            log += name;
            return use;
        };
    };
    State<bool> innerUses = mutableStateOf(true);
    Scene s(elementRoot([&, innerUses]() -> Element {
        return Column(Modifier{}.onKey(handler("root ", false)),
                      Box(Modifier{}.onKey(handler("first ", false)), Text("a")),
                      Box(Modifier{}.onKey(handler("box ", innerUses.get())),
                          Button("b", Modifier{}.clickable([] {})
                                          .onKey(handler("button ", false)))),
                      Box(Modifier{}.onKey(handler("last ", false)), Text("c")));
    }));
    // Nothing focused: the last element in the tree first.
    CHECK(s.press('X'));
    CHECK(log == "last button box ");
    // Focused: the button and what holds it first, innermost first.
    log.clear();
    s.press(Key::Tab);
    CHECK(s.press('X'));
    CHECK(log == "button box ");
    // Nobody uses it: every handler is asked once.
    log.clear();
    innerUses = false;
    s.frame();
    CHECK(!s.press('X'));
    CHECK(log == "button box root last first ");
    std::printf("ok: handlers run innermost first\n");
}

void test_several_handlers() {
    std::string log;
    Scene s(elementRoot([&]() -> Element {
        return Column(Modifier{}
                          .onKey([&](const KeyEvent&) { log += "1"; return false; })
                          .onKey([&](const KeyEvent&) { log += "2"; return true; })
                          .onKey([&](const KeyEvent&) { log += "3"; return true; }),
                      Text("x"));
    }));
    CHECK(s.press('Q'));
    CHECK(log == "12");
    std::printf("ok: several handlers on one element\n");
}

void test_tab_and_escape() {
    bool takeTab = false;
    int escapes = 0;
    State<bool> escapeShortcut = mutableStateOf(false);
    Scene s(elementRoot([&, escapeShortcut]() -> Element {
        Modifier m;
        m.onKey([&](const KeyEvent& e) { return takeTab && e.key == Key::Tab; });
        if (escapeShortcut.get()) m.shortcut(Key::Escape, [&] { ++escapes; });
        return Column(m, Button("a", Modifier{}.clickable([] {})),
                      Button("b", Modifier{}.clickable([] {})));
    }));
    // Tab moves focus when no handler takes it.
    CHECK(s.press(Key::Tab));
    Node* first = s.comp.focusedNode();
    CHECK(first != nullptr);
    takeTab = true;
    CHECK(s.press(Key::Tab));
    CHECK(s.comp.focusedNode() == first);
    // Escape drops focus first; with nothing focused it is unused, so a host
    // may close the window.
    CHECK(s.press(Key::Escape));
    CHECK(s.comp.focusedNode() == nullptr);
    CHECK(!s.press(Key::Escape));
    // An Escape shortcut comes before both.
    escapeShortcut = true;
    s.frame();
    CHECK(s.press(Key::Escape));
    CHECK(escapes == 1);
    std::printf("ok: Tab and Escape when unused\n");
}

void test_state_and_recomposition() {
    State<int> speed = mutableStateOf(1);
    State<bool> playing = mutableStateOf(false);
    Scene s(elementRoot([speed, playing]() -> Element {
        const int sp = speed.get();
        return Column(Modifier{}
                          .shortcut(' ', [playing] { playing = !playing.get(); })
                          // Captures this composition's value: a stale
                          // handler would keep doubling 1.
                          .shortcut('+', [speed, sp] { speed = sp * 2; })
                          .shortcut('-', [speed, sp] { speed = sp > 1 ? sp / 2 : 1; }),
                      Text(playing.get() ? "playing" : "paused"),
                      Text(std::to_string(sp) + "x"));
    }));
    CHECK(s.frame() == "idle");
    CHECK(s.press(Key::Space, 0, U' '));
    CHECK(s.frame() == " playing 1x");
    s.press(0x6B, 0, U'+');
    CHECK(s.frame() == " playing 2x");
    s.press(0x6B, 0, U'+');
    CHECK(s.frame() == " playing 4x");
    s.press(0x6D, 0, U'-');
    CHECK(s.frame() == " playing 2x");
    std::printf("ok: shortcuts write State\n");
}

void test_removed_and_added() {
    int count = 0;
    State<bool> shown = mutableStateOf(true);
    Scene s(elementRoot([&, shown]() -> Element {
        return Column(If(shown.get(),
                         Box(Modifier{}.shortcut('k', [&] { ++count; }), Text("k"))),
                      Text("x"));
    }));
    CHECK(s.type('k'));
    shown = false;
    s.frame();
    CHECK(!s.type('k'));
    shown = true;
    s.frame();
    CHECK(s.type('k'));
    CHECK(count == 2);
    std::printf("ok: handlers follow the tree\n");
}

void test_handler_throws() {
    int after = 0;
    Scene s(elementRoot([&]() -> Element {
        return Column(Modifier{}.shortcut('t', [] { throw std::runtime_error("boom"); }),
                      Box(Modifier{}.shortcut('u', [&] { ++after; }), Text("x")));
    }));
    CHECK(s.type('t'));   // reported, and counted as used
    CHECK(s.errors.size() == 1);
    CHECK(s.errors.size() == 1 && s.errors[0].find("boom") != std::string::npos);
    s.errors.clear();
    CHECK(s.type('u'));
    CHECK(after == 1);
    std::printf("ok: a throwing handler is reported\n");
}

void test_popup_escape() {
    int escapes = 0;
    State<int> sel = mutableStateOf(0);
    Scene s(elementRoot([&, sel]() -> Element {
        return Column(Modifier{}.shortcut(Key::Escape, [&] { ++escapes; }),
                      Dropdown(sel, {"a", "b"}));
    }));
    s.press(Key::Tab);
    s.press(Key::Space, 0, U' ');
    CHECK(s.comp.popupNode() != nullptr);
    CHECK(s.press(Key::Escape));   // closes the list, not the shortcut
    CHECK(s.comp.popupNode() == nullptr && escapes == 0);
    CHECK(s.press(Key::Escape));
    CHECK(escapes == 1);
    std::printf("ok: Escape closes an open list first\n");
}

void test_classic_api() {
    int hits = 0;
    Scene s([&](ComposeScope& c) {
        Column(c, Modifier{}.shortcut(Key::Enter, [&] { ++hits; }),
               [](ComposeScope& cc) { Text(cc, "x"); });
    });
    CHECK(s.press(Key::Enter));
    CHECK(hits == 1);
    std::printf("ok: classic API\n");
}

void test_match_rules() {
    auto ev = [](char32_t ch, int mods) { return KeyEvent{0, mods, ch, false}; };
    CHECK(detail::matchesChar(ev(U'a', 0), U'A', 0));
    CHECK(!detail::matchesChar(ev(U'a', Shift), U'a', 0));
    CHECK(detail::matchesChar(ev(U'?', Shift), U'?', 0));
    CHECK(detail::matchesChar(ev(U'?', 0), U'?', Shift));
    CHECK(!detail::matchesChar(ev(U'?', Alt), U'?', 0));
    CHECK(!detail::matchesChar(ev(0, 0), 0, 0));
    CHECK(detail::matchesChar(ev(U'\u017C', 0), U'\u017C', 0));
    KeyEvent e{Key::Space, Shift | Alt, U' ', false};
    CHECK(e.shift() && e.alt() && !e.ctrl());
    std::printf("ok: matching rules\n");
}

} // namespace

int main() {
    test_key_codes();
    test_characters();
    test_text_field_keeps_typing();
    test_focused_button_first();
    test_order();
    test_several_handlers();
    test_tab_and_escape();
    test_state_and_recomposition();
    test_removed_and_added();
    test_handler_throws();
    test_popup_escape();
    test_classic_api();
    test_match_rules();
    std::printf("Key tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
