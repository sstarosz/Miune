// Miune — tests for Button with an action and a style.

#include <cstdio>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::DrawCall;
using test::Scene;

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

// What a frame drew for the button: its fill, its outline and its label.
struct Look {
    const DrawCall* fill = nullptr;
    const DrawCall* line = nullptr;
    const DrawCall* label = nullptr;
};
Look look(const Scene& s) {
    Look l;
    for (const DrawCall& c : s.canvas.calls) {
        if (c.kind == DrawCall::Kind::FillRoundedRect && !l.fill) l.fill = &c;
        if (c.kind == DrawCall::Kind::StrokeRoundedRect && !l.line) l.line = &c;
        if (c.kind == DrawCall::Kind::Text && !l.label) l.label = &c;
    }
    return l;
}

void test_action() {
    State<int> clicks = State(0);
    Scene s(elementRoot([clicks]() -> Element {
        return Button("Step", [clicks] { clicks = clicks.value() + 1; });
    }));
    CHECK(s.clickText("Step"));
    CHECK(clicks.value() == 1);
    // Enter on the focused button runs it too.
    s.composer.handleKeyDown(Key::Tab);
    s.composer.handleKeyDown(Key::Enter);
    CHECK(clicks.value() == 2);
    std::printf("ok: a button runs its action\n");
}

void test_disabled() {
    State<int> clicks = State(0);
    Scene s(elementRoot([clicks]() -> Element {
        return Button("Save", [clicks] { clicks = clicks.value() + 1; }, {.enabled = false});
    }));
    CHECK(s.clickText("Save"));
    s.composer.handleKeyDown(Key::Tab);
    s.composer.handleKeyDown(Key::Enter);
    CHECK(clicks.value() == 0);
    const Look l = look(s);
    const Theme t = Theme::Light();
    CHECK(l.fill && l.fill->color.a < t.primary.a); // dimmed
    CHECK(l.label && l.label->color.a < t.onPrimary.a);
    std::printf("ok: a disabled button is dimmed and takes no clicks\n");
}

void test_styles() {
    const Theme t = Theme::Light();
    const auto with = [](ButtonOptions o) {
        return [o]() -> Element { return Button("Go", [] {}, o); };
    };
    {
        Scene s(elementRoot(with({})));
        const Look l = look(s);
        CHECK(l.fill && l.fill->color == t.primary && !l.line);
        CHECK(l.label && l.label->color == t.onPrimary);
    }
    {
        Scene s(elementRoot(with({.style = ButtonStyle::Secondary})));
        const Look l = look(s);
        CHECK(l.fill && l.fill->color == t.surface);
        CHECK(l.line && l.line->color == t.border);
        CHECK(l.label && l.label->color == t.text);
    }
    {
        Scene s(elementRoot(with({.style = ButtonStyle::Text})));
        const Look l = look(s);
        CHECK(!l.fill && !l.line);
        CHECK(l.label && l.label->color == t.primary);
    }
    {
        Scene s(elementRoot(with({.style = ButtonStyle::Danger})));
        const Look l = look(s);
        CHECK(l.fill && l.fill->color == t.danger && !l.line);
        CHECK(l.label && l.label->color == t.onPrimary);
    }
    {   // Selected: drawn as Primary, whatever its style.
        Scene s(elementRoot(with({.style = ButtonStyle::Secondary, .selected = true})));
        const Look l = look(s);
        CHECK(l.fill && l.fill->color == t.primary && !l.line);
        CHECK(l.label && l.label->color == t.onPrimary);
    }
    // The style alone, without the braces.
    Scene s(elementRoot([]() -> Element { return Button("Go", [] {}, ButtonStyle::Secondary); }));
    CHECK(look(s).line != nullptr);
    std::printf("ok: each style draws its theme colors\n");
}

// A Text button shows a tint under the pointer, as it has no fill of its own.
void test_text_hover() {
    Scene s(elementRoot([]() -> Element {
        return Button("More", [] {}, ButtonStyle::Text, Modifier{}.size(80, 30));
    }));
    CHECK(!look(s).fill);
    s.composer.handleMouseMove(40, 15);
    s.frame();
    const Look l = look(s);
    CHECK(l.fill && l.fill->color.a > 0 && l.fill->color.a < 60);
    std::printf("ok: a text button shows a tint under the pointer\n");
}

} // namespace

int main() {
    test_action();
    test_disabled();
    test_styles();
    test_text_hover();
    std::printf("Button tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
