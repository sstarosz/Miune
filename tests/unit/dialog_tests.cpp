// Miune — tests for Dialog.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>

#include "miune/core/choice.hpp"
#include "miune/core/dialog.hpp"
#include "miune/core/element.hpp"
#include "miune/core/grid.hpp"
#include "miune/core/state.hpp"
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

constexpr int kWidth = 800;
constexpr int kHeight = 600;

// A button that opens a question about deleting something, with the dialog in
// the middle of a column, before other elements.
struct Question {
    State<bool> open{false};
    State<int> deleted{0};
    State<int> behind{0};
    State<int> shortcuts{0};
    Scene scene;

    Question()
        : scene(elementRoot([open = open,
                             deleted = deleted,
                             behind = behind,
                             shortcuts = shortcuts]() -> Element {
                    const auto count = [](State<int> number) {
                        return [number] { number = number.value() + 1; };
                    };
                    return Column(
                        Modifier{}.fillMaxWidth().fillMaxHeight().shortcut(Key::P,
                                                                           count(shortcuts)),
                        Button("Open", [open] { open = true; }, Modifier{}.key("opener")),
                        Dialog(open,
                               {.title = "Delete the route?", .width = 400},
                               Text("This can't be undone."),
                               DialogButton("Cancel"),
                               DialogButton("Delete", count(deleted), ButtonStyle::Danger)),
                        Button("Behind",
                               count(behind),
                               Modifier{}.fillMaxWidth().weight(1).key("behind")));
                }),
                kWidth,
                kHeight) {}

    void press(Key key, Mods mods = {}) {
        scene.composer.handleKeyDown(key, mods);
        scene.frame();
    }
    void click(std::string_view text) {
        CHECK(scene.clickText(text));
        scene.frame();
    }
    bool shown() { return scene.canvas.findText("Delete the route?") != nullptr; }
};

void test_opens_centered_and_on_top() {
    Question q;
    CHECK(!q.shown());
    const Rect before = q.scene.node("behind")->bounds;
    q.click("Open");
    CHECK(q.shown());
    const Rect after = q.scene.node("behind")->bounds;
    CHECK(after.y == before.y && after.h == before.h); // takes no room in the column
    // The scrim, over all of the window, comes after everything behind it.
    const auto& calls = q.scene.canvas.calls;
    std::size_t scrim = 0;
    std::size_t behind = 0;
    std::size_t title = 0;
    for (std::size_t index = 0; index < calls.size(); ++index) {
        if (calls[index].kind == DrawCall::Kind::FillRect && calls[index].rect.w == kWidth &&
            calls[index].rect.h == kHeight) {
            scrim = index;
        }
        behind = calls[index].text == "Behind" ? index : behind;
        title = calls[index].text == "Delete the route?" ? index : title;
    }
    CHECK(behind < scrim && scrim < title);
    CHECK(q.scene.canvas.clipsBalanced());
    // The card: 400 wide, in the middle.
    bool centered = false;
    for (const DrawCall& call : q.scene.canvas.of(DrawCall::Kind::FillRoundedRect)) {
        const bool middle = call.rect.x == (kWidth - 400) / 2 &&
                            std::abs(2 * call.rect.y + call.rect.h - kHeight) <= 1;
        centered = centered || (call.rect.w == 400 && middle);
    }
    CHECK(centered);
    std::printf("ok: a dialog opens in the middle, on top, and takes no room\n");
}

void test_buttons_close() {
    Question q;
    q.click("Open");
    q.click("Cancel");
    CHECK(!q.shown());
    CHECK(q.deleted.value() == 0);
    q.click("Open");
    q.click("Delete");
    CHECK(!q.shown());
    CHECK(q.deleted.value() == 1);
    std::printf("ok: each button closes the dialog, after its action\n");
}

void test_nothing_behind_reacts() {
    Question q;
    q.click("Open");
    q.scene.click(kWidth / 2, kHeight - 5); // on the button behind, beside the card
    q.scene.frame();
    CHECK(q.behind.value() == 0);
    CHECK(q.shown()); // a click beside it does not close it
    q.press(Key::P);
    CHECK(q.shortcuts.value() == 0);
    q.press(Key::Escape);
    CHECK(!q.shown());
    q.press(Key::P);
    CHECK(q.shortcuts.value() == 1);
    q.scene.click(kWidth / 2, kHeight - 5);
    q.scene.frame();
    CHECK(q.behind.value() == 1);
    std::printf("ok: nothing behind an open dialog takes the mouse or a key\n");
}

void test_focus() {
    Question q;
    q.press(Key::Tab);
    const Node* opener = q.scene.composer.focusedNode();
    CHECK(opener && opener->key == "opener");
    q.press(Key::Enter);
    CHECK(q.shown());
    // On Cancel, so that a second Enter deletes nothing. Tab stays inside.
    q.press(Key::Tab);
    q.press(Key::Tab);
    q.press(Key::Enter);
    CHECK(!q.shown());
    CHECK(q.deleted.value() == 0);
    CHECK(q.scene.composer.focusedNode() == opener);
    q.press(Key::Enter);
    q.press(Key::Tab);
    q.press(Key::Enter);
    CHECK(q.deleted.value() == 1);
    CHECK(q.scene.composer.focusedNode() == opener);
    std::printf("ok: the focus moves into the dialog, stays there and goes back\n");
}

void test_form() {
    State<bool> open{false};
    State<std::string> name{std::string("A")};
    State<int> renamed{0};
    Scene scene(elementRoot([open, name, renamed]() -> Element {
        return Box(Modifier{}.fillMaxWidth().fillMaxHeight(),
                   Dialog(open,
                          {.title = "Rename"},
                          TextField(name, Modifier{}.fillMaxWidth()),
                          DialogButton("Cancel"),
                          DialogButton("Rename it",
                                       [renamed] { renamed = renamed.value() + 1; },
                                       {.enabled = !name.value().empty()})));
    }));
    open = true;
    scene.frame();
    scene.composer.handleKeyDown(Key::Backspace); // in the field, which has the focus
    scene.frame();
    CHECK(name.value().empty());
    scene.composer.handleKeyDown(Key::Enter); // the button is disabled
    scene.frame();
    CHECK(open.value() && renamed.value() == 0);
    scene.composer.handleText("B");
    scene.frame();
    scene.composer.handleKeyDown(Key::Enter);
    scene.frame();
    CHECK(!open.value() && renamed.value() == 1 && name.value() == "B");
    std::printf("ok: Enter in a form presses the Primary button\n");
}

void test_low_window_scrolls() {
    Scene scene(elementRoot([]() -> Element {
                    return Dialog(true,
                                  [] {},
                                  {.title = "Long"},
                                  Column(Modifier{}, For(60, [](int row) -> Element {
                                             return Text("Row " + std::to_string(row));
                                         })),
                                  DialogButton("Close"));
                }),
                500,
                300);
    const DrawCall* button = scene.canvas.findText("Close");
    CHECK(button && button->rect.y + button->rect.h < 300 - DialogNode::kMargin);
    const float before = scene.canvas.findText("Row 3")->rect.y;
    scene.composer.handleMouseWheel(250, 150, -1.f);
    scene.frame();
    CHECK(scene.canvas.findText("Row 3")->rect.y < before);
    CHECK(scene.canvas.findText("Close")->rect.y == button->rect.y);
    std::printf("ok: in a low window the content scrolls and the buttons stay\n");
}

// A dialog that opens another one, with a dropdown in it.
void test_dialog_over_dialog() {
    State<bool> first{true};
    State<bool> second{false};
    State<int> unit{0};
    Scene scene(elementRoot([first, second, unit]() -> Element {
        return Column(Modifier{}.fillMaxWidth().fillMaxHeight(),
                      // Before the first in the tree: the last to open is on top.
                      Dialog(second,
                             {.title = "Second"},
                             Dropdown(unit, {"meters", "miles"}),
                             DialogButton("Done")),
                      Dialog(first,
                             {.title = "First"},
                             Button("More", [second] { second = true; }),
                             DialogButton("Close")));
    }));
    CHECK(scene.clickText("More"));
    scene.frame();
    CHECK(second.value());
    const auto texts = scene.canvas.texts();
    const auto at = [&texts](std::string_view text) {
        return std::ranges::find(texts, text) - texts.begin();
    };
    CHECK(at("First") < at("Second"));
    CHECK(scene.clickText("meters"));
    scene.frame();
    CHECK(scene.clickText("miles"));
    scene.frame();
    CHECK(unit.value() == 1);
    scene.composer.handleKeyDown(Key::Escape);
    scene.frame();
    CHECK(!second.value() && first.value()); // one at a time
    CHECK(scene.composer.focusedNode() && scene.composer.focusedNode()->kind == NodeKind::Button);
    scene.composer.handleKeyDown(Key::Escape);
    scene.frame();
    CHECK(!first.value());
    std::printf("ok: a dialog opens over another one\n");
}

void test_kept_by_the_app() {
    State<std::optional<std::string>> toDelete{std::optional<std::string>{}};
    State<std::string> deleted{std::string()};
    bool fail = true;
    Scene scene(elementRoot([toDelete, deleted, &fail]() -> Element {
        return Dialog(toDelete.value().has_value(),
                      [toDelete] { toDelete = std::nullopt; },
                      {.title = "Delete " + toDelete.value().value_or("") + "?"},
                      [] { return Text("Sure?"); },
                      DialogButton("Yes", [toDelete, deleted, &fail] {
                          if (fail) {
                              throw std::runtime_error("disk full");
                          }
                          deleted = toDelete.value().value();
                      }));
    }));
    toDelete = std::optional<std::string>("Route 7");
    scene.frame();
    CHECK(scene.canvas.findText("Delete Route 7?"));
    CHECK(scene.canvas.findText("Sure?"));
    scene.clickText("Yes");
    scene.frame();
    CHECK(scene.errors.size() == 1);
    CHECK(scene.canvas.findText("Delete Route 7?")); // still open after a failure
    fail = false;
    scene.clickText("Yes");
    scene.frame();
    CHECK(deleted.value() == "Route 7"); // the action still sees what it is about
    CHECK(!scene.canvas.findText("Sure?"));
    std::printf("ok: a dialog about a value the app keeps\n");
}

// Between two elements it leaves no gap and takes no cell, open or closed.
void test_takes_no_room() {
    const State<bool> open{false};
    const auto box = [](const char* key) { return Box(Modifier{}.size(20, 20).key(key)); };
    const auto dialog = [open] {
        return Dialog(open, {.title = "Sure?"}, Text("Yes or no"), DialogButton("Yes"));
    };
    Scene column(elementRoot([&]() -> Element {
        return Column({.spacing = 10}, box("a"), dialog(), box("b"));
    }));
    Scene grid(elementRoot([&]() -> Element {
        return Grid({.minCellWidth = 100, .spacing = 10}, box("a"), dialog(), box("b"));
    }), 210, 200);
    for (const bool isOpen : {false, true}) {
        open = isOpen;
        column.frame();
        grid.frame();
        CHECK((column.canvas.findText("Sure?") != nullptr) == isOpen);
        CHECK(column.node("b")->bounds.y == 30);
        CHECK(grid.node("b")->bounds.x == 110 && grid.node("b")->bounds.y == 0);
    }
    std::printf("ok: a dialog takes no room where it stands\n");
}

} // namespace

int main() {
    test_takes_no_room();
    test_opens_centered_and_on_top();
    test_buttons_close();
    test_nothing_behind_reacts();
    test_focus();
    test_form();
    test_low_window_scrolls();
    test_dialog_over_dialog();
    test_kept_by_the_app();
    std::printf("%d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
