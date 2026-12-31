// Miune — tests for the clipboard: the keys in the text fields and an app's own copy.

#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

#include "miune/core/clipboard.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/number_field.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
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

constexpr Mods kCtrl = Mods::Ctrl;
constexpr Mods kShift = Mods::Shift;

// A single-line field, focused by a click.
struct Field {
    const State<std::string> text;
    Scene scene;
    explicit Field(std::string start)
        : text(std::move(start)),
          scene(elementRoot([text = text]() -> Element {
              return Column(TextField(text, Modifier{}.key("field").width(200)));
          })) {
        scene.click(*scene.node("field"));
        scene.composer.handleKeyDown(Key::End);
    }
    bool press(Key key, Mods mods = {}) {
        const bool used = scene.composer.handleKeyDown(key, mods);
        scene.frame();
        return used;
    }
};

void test_copy_and_paste() {
    Field field("Hel");
    copyToClipboard("before");
    CHECK(!field.press(Key::C, kCtrl)); // nothing is selected
    CHECK(!field.press(Key::X, kCtrl));
    CHECK(clipboardText() == "before" && field.text.value() == "Hel");

    field.press(Key::A, kCtrl);
    CHECK(field.press(Key::C, kCtrl));
    CHECK(clipboardText() == "Hel" && field.text.value() == "Hel");
    field.press(Key::End);
    CHECK(field.press(Key::V, kCtrl));
    CHECK(field.press(Key::V, kCtrl)); // behind the first
    CHECK(field.text.value() == "HelHelHel");
    field.press(Key::Left, kShift);
    CHECK(field.press(Key::X, kCtrl));
    CHECK(clipboardText() == "l" && field.text.value() == "HelHelHe");
    field.press(Key::A, kCtrl);
    field.press(Key::V, kCtrl); // in place of what is selected
    CHECK(field.text.value() == "l");
    CHECK(field.scene.errors.empty());
}

void test_older_keys() {
    Field field("Hel");
    field.press(Key::A, kCtrl);
    CHECK(field.press(Key::Insert, kCtrl));
    CHECK(clipboardText() == "Hel");
    CHECK(field.press(Key::Delete, kShift));
    CHECK(field.text.value().empty());
    CHECK(field.press(Key::Insert, kShift));
    CHECK(field.text.value() == "Hel");
    // Without a selection it is the Delete key.
    field.press(Key::Home);
    copyToClipboard("kept");
    field.press(Key::Delete, kShift);
    CHECK(field.text.value() == "el" && clipboardText() == "kept");
}

void test_other_keys_stay() {
    Field field("Hel");
    copyToClipboard("pasted");
    field.press(Key::A, kCtrl);
    CHECK(!field.press(Key::V, kCtrl | Mods::Alt)); // AltGr+V types a letter
    CHECK(!field.press(Key::C, kCtrl | kShift));    // left for a shortcut
    CHECK(field.text.value() == "Hel" && clipboardText() == "pasted");
    copyToClipboard("");
    CHECK(field.press(Key::V, kCtrl)); // the selected text stays
    CHECK(field.text.value() == "Hel");
}

void test_pasted_text_fits_the_field() {
    Field field("");
    copyToClipboard("Gdy\u0144\r\nHel\tport\r\n");
    field.press(Key::V, kCtrl);
    CHECK(field.text.value() == "Gdy\u0144 Hel port");

    using detail::pastedText;
    CHECK(pastedText("a\r\nb\rc\nd", false) == "a\nb\nc\nd");
    CHECK(pastedText("a\tb\n", false) == "a\tb\n");
    CHECK(pastedText("a\n\nb\n\n", true) == "a  b");
    CHECK(pastedText("\n", true).empty());
    CHECK(pastedText("a\x01\x1B\x7F" "b", false) == "ab");
    CHECK(pastedText("\u20AC\xC4z\x85\U0001F6A2\xE2\x82", false) == "\u20ACz\U0001F6A2");
}

void test_text_area() {
    const State<std::string> text = State(std::string("one"));
    Scene scene(elementRoot([text]() -> Element {
        return Column(TextArea(text, Modifier{}.key("area").width(200).height(100)));
    }));
    scene.click(*scene.node("area"));
    scene.composer.handleKeyDown(Key::End, kCtrl);
    copyToClipboard("\r\ntwo\r\n");
    CHECK(scene.composer.handleKeyDown(Key::V, kCtrl));
    CHECK(text.value() == "one\ntwo\n");
    scene.frame();
    scene.composer.handleKeyDown(Key::A, kCtrl);
    CHECK(scene.composer.handleKeyDown(Key::X, kCtrl));
    CHECK(text.value().empty() && clipboardText() == "one\ntwo\n");
    scene.frame();
    CHECK(scene.errors.empty());
}

void test_number_field() {
    const State<double> speed = State(12.0);
    Scene scene(elementRoot([speed]() -> Element {
        return Column(NumberField(speed, {.min = 0, .max = 40}, Modifier{}.key("speed")));
    }));
    scene.click(*scene.node("speed"));
    const auto paste = [&scene](const char* pasted) {
        copyToClipboard(pasted);
        scene.composer.handleKeyDown(Key::A, kCtrl);
        scene.composer.handleKeyDown(Key::V, kCtrl);
        scene.frame();
    };
    paste("18\n");
    CHECK(speed.value() == 18);
    paste("99"); // out of the range, as if it was typed
    CHECK(speed.value() == 18);
    CHECK(scene.canvas.findText("99"));
    paste("20");
    CHECK(speed.value() == 20);
    CHECK(scene.errors.empty());
}

// The clipboard of a window: for the thread it runs on.
void test_window() {
    copyToClipboard("in memory");
    detail::MemoryClipboard system;
    {
        const detail::UseClipboard use(system);
        copyToClipboard("Hel");
        CHECK(system.read() == "Hel" && clipboardText() == "Hel");
        bool refused = false;
        std::thread([&refused] {
            try {
                copyToClipboard("from another thread");
            } catch (const std::logic_error&) {
                refused = true;
            }
        }).join();
        CHECK(refused && system.read() == "Hel");
    }
    CHECK(clipboardText() == "in memory");
}

} // namespace

int main() {
    test_copy_and_paste();
    test_older_keys();
    test_other_keys_stay();
    test_pasted_text_fits_the_field();
    test_text_area();
    test_number_field();
    test_window();
    std::printf("clipboard tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
