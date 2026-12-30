// Miune — tests for MenuButton, MenuBar, Modifier::contextMenu and Shortcut.

#include <cstdio>
#include <stdexcept>
#include <string>

#include "miune/core/element.hpp"
#include "miune/core/menu.hpp"
#include "miune/core/menu_bar.hpp"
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

static_assert((Mods::Ctrl + Key::S).matches(KeyEvent{Key::S, Mods::Ctrl}));
static_assert(!(Mods::Ctrl + Key::S).matches(KeyEvent{Key::S, Mods::None}));
static_assert(!Shortcut{}.matches({}));

struct Log {
    State<std::string> picked{std::string()};
    std::function<void()> pick(std::string name) const {
        return [picked = picked, name = std::move(name)] { picked = picked.value() + name + " "; };
    }
};

struct MenuScene {
    Log log;
    State<bool> grid{true};
    Scene scene;

    MenuScene()
        : scene(elementRoot([log = log, grid = grid]() -> Element {
                    return Column(
                        Modifier{}.fillMaxWidth().fillMaxHeight(),
                        MenuButton("Route",
                                   {MenuItem("Save",
                                             log.pick("save"),
                                             {.shortcut = Mods::Ctrl + Key::S}),
                                    MenuItem("Export", log.pick("export"), {.enabled = false}),
                                    MenuItem("Show grid", grid),
                                    MenuDivider(),
                                    MenuItem("Delete", log.pick("delete"))}),
                        Button("Behind", log.pick("behind"), Modifier{}.fillMaxWidth()));
                }),
                400,
                300) {}

    void press(Key key, Mods mods = {}) {
        scene.composer.handleKeyDown(key, mods);
        scene.frame();
    }
    void click(std::string_view text) {
        CHECK(scene.clickText(text));
        scene.frame();
    }
    bool shown() { return scene.canvas.findText("Delete") != nullptr; }
};

void test_shortcut_text() {
    CHECK((Mods::Ctrl + Key::S).text() == "Ctrl+S");
    CHECK(((Mods::Shift | Mods::Ctrl) + Key::F12).text() == "Ctrl+Shift+F12");
    CHECK(Shortcut(Key::Delete).text() == "Delete");
    CHECK(Shortcut().text().empty());
    std::printf("ok: a shortcut reads as a menu shows it\n");
}

void test_mouse() {
    MenuScene m;
    CHECK(!m.shown());
    m.click("Route");
    CHECK(m.shown());
    CHECK(m.scene.canvas.findText("Ctrl+S"));
    CHECK(m.scene.canvas.clipsBalanced());
    m.click("Export"); // disabled
    CHECK(m.shown());
    m.click("Save");
    CHECK(!m.shown());
    CHECK(m.log.picked.value() == "save ");
    // A click elsewhere, or on the button again, only closes it.
    m.click("Route");
    m.scene.click(390, 290);
    m.scene.frame();
    CHECK(!m.shown());
    m.click("Route");
    m.click("Route");
    CHECK(!m.shown());
    CHECK(m.log.picked.value() == "save ");
    std::printf("ok: the mouse opens a menu and picks from it\n");
}

void test_check_mark() {
    MenuScene m;
    m.click("Route");
    const std::size_t withMark = m.scene.canvas.of(DrawCall::Kind::Line).size();
    m.click("Show grid");
    CHECK(!m.grid.value());
    m.click("Route");
    CHECK(m.scene.canvas.of(DrawCall::Kind::Line).size() == withMark - 1);
    std::printf("ok: an item with a State has a check mark and turns it over\n");
}

void test_keyboard() {
    MenuScene m;
    m.press(Key::Tab);
    m.press(Key::Enter); // opens on Save
    CHECK(m.shown());
    m.press(Key::Down); // past Export
    m.press(Key::Down); // past the line
    m.press(Key::Enter);
    CHECK(m.log.picked.value() == "delete ");
    CHECK(!m.shown());
    m.press(Key::Down);
    m.press(Key::Up); // around the top
    m.press(Key::Space);
    CHECK(m.log.picked.value() == "delete delete ");
    m.press(Key::Down);
    m.press(Key::Escape);
    CHECK(!m.shown());
    CHECK(m.scene.composer.focusedNode() &&
          m.scene.composer.focusedNode()->kind == NodeKind::MenuButton);
    CHECK(!m.scene.composer.handleKeyDown(Key::F4, Mods::Alt));
    std::printf("ok: the keyboard opens a menu, moves in it and picks\n");
}

void test_shortcut_while_closed() {
    MenuScene m;
    m.press(Key::S);
    CHECK(m.log.picked.value().empty());
    m.press(Key::S, Mods::Ctrl);
    CHECK(m.log.picked.value() == "save ");
    std::printf("ok: the shortcut of an item works while the menu is closed\n");
}

void rightClick(Scene& scene, int x, int y) {
    scene.composer.handleMouseMove(x, y);
    scene.composer.handleMouseDown(x, y, PointerButton::Right);
    scene.composer.handleMouseUp(x, y, PointerButton::Right);
    scene.frame();
}

// Two rows of 40, each with its menu; the second also takes the pointer, and
// has a part inside of it that keeps the right button.
void test_context_menu() {
    Log log;
    State<bool> shown{true};
    Scene scene(elementRoot([log, shown]() -> Element {
                    const auto row = [&log](const std::string& name) {
                        return Modifier{}.fillMaxWidth().height(40).contextMenu(
                            {MenuItem("Open", log.pick(name)),
                             MenuItem("Remove", log.pick("remove" + name), {.shortcut = Key::Delete})});
                    };
                    return Column(
                        Modifier{}.fillMaxWidth().fillMaxHeight(),
                        If(shown, Box(row("1"), Button("First", [] {}))),
                        Box(row("2").pointerInput([](const PointerEvent&) {}),
                            Box(Modifier{}
                                    .size(40, 40)
                                    .align(Alignment::TopEnd)
                                    .pointerInput([log](const PointerEvent& e) {
                                        if (e.type == PointerEventType::Press) {
                                            log.pick("inside")();
                                        }
                                    }))));
                }),
                400,
                300);
    rightClick(scene, 200, 20);
    const DrawCall* open = scene.canvas.findText("Open");
    CHECK(open && open->rect.x > 200 && open->rect.y > 20); // at the pointer
    scene.clickText("Open");
    scene.frame();
    CHECK(log.picked.value() == "1 ");
    rightClick(scene, 200, 20);
    rightClick(scene, 100, 60); // closes the first, opens the second
    scene.clickText("Open");
    scene.frame();
    CHECK(log.picked.value() == "1 2 "); // before the element's own pointerInput
    rightClick(scene, 390, 60);
    CHECK(!scene.canvas.findText("Open"));
    CHECK(log.picked.value() == "1 2 inside ");

    // At the edge, to the other side of the pointer.
    rightClick(scene, 340, 60);
    CHECK(scene.canvas.findText("Open")->rect.x < 340);
    scene.composer.handleKeyDown(Key::Escape);
    scene.frame();

    // By key, for the element with the focus in it; its shortcuts work then too.
    scene.composer.handleKeyDown(Key::Delete);
    CHECK(log.picked.value() == "1 2 inside ");
    scene.composer.handleKeyDown(Key::Tab);
    scene.composer.handleKeyDown(Key::Delete);
    CHECK(log.picked.value() == "1 2 inside remove1 ");
    scene.composer.handleKeyDown(Key::F10, Mods::Shift);
    scene.composer.handleKeyDown(Key::Enter);
    CHECK(log.picked.value() == "1 2 inside remove1 1 ");
    scene.composer.handleKeyDown(Key::ContextMenu);
    scene.frame();
    CHECK(scene.canvas.findText("Open"));

    // Its element goes away while it is open.
    shown = false;
    scene.frame();
    CHECK(!scene.canvas.findText("Open"));
    CHECK(!scene.composer.popupNode());
    std::printf("ok: a right click opens the menu of an element\n");
}

struct BarScene {
    Log log;
    State<std::string> text{std::string()};
    State<bool> barShown{true};
    Scene scene;

    BarScene()
        : scene(elementRoot([log = log, text = text, barShown = barShown]() -> Element {
                    return Column(
                        Modifier{}.fillMaxWidth().fillMaxHeight(),
                        If(barShown,
                           MenuBar(Menu("File",
                                        {MenuItem("Save",
                                                  log.pick("save"),
                                                  {.shortcut = Mods::Ctrl + Key::S})}),
                                   Menu("View", {MenuItem("Zoom", log.pick("zoom"))}),
                                   Menu("None", {}))),
                        TextField(text, Modifier{}.fillMaxWidth()));
                }),
                400,
                300) {}

    void press(Key key, Mods mods = {}) {
        scene.composer.handleKeyDown(key, mods);
        scene.frame();
    }
    void click(std::string_view name) {
        CHECK(scene.clickText(name));
        scene.frame();
    }
    void moveTo(std::string_view name) {
        const DrawCall* call = scene.canvas.findText(name);
        CHECK(call);
        if (call) {
            scene.composer.handleMouseMove(static_cast<int>(call->rect.x) + 2,
                                           static_cast<int>(call->rect.y) + 2);
            scene.frame();
        }
    }
    bool shows(std::string_view name) { return scene.canvas.findText(name) != nullptr; }
};

void test_bar_mouse() {
    BarScene b;
    b.moveTo("View"); // nothing is open yet
    CHECK(!b.shows("Zoom"));
    b.click("File");
    CHECK(b.shows("Save"));
    b.moveTo("View");
    CHECK(b.shows("Zoom") && !b.shows("Save"));
    b.click("View"); // opened on the way to this click: stays
    CHECK(b.shows("Zoom"));
    b.click("View");
    CHECK(!b.shows("Zoom"));
    b.moveTo("File");
    CHECK(!b.shows("Save"));
    b.click("View");
    b.click("Zoom");
    CHECK(b.log.picked.value() == "zoom ");
    CHECK(!b.shows("Zoom"));
    b.click("File");
    b.moveTo("None"); // it has no items
    CHECK(!b.shows("Save"));
    CHECK(!b.scene.composer.popupNode());
    std::printf("ok: an open menu of a bar follows the pointer\n");
}

void test_bar_keeps_focus() {
    BarScene b;
    b.scene.click(200, 40);
    b.scene.frame();
    CHECK(b.scene.composer.focusedNode()->kind == NodeKind::TextField);
    b.click("File");
    b.press(Key::Escape);
    b.click("View");
    b.click("Zoom");
    CHECK(b.scene.composer.focusedNode()->kind == NodeKind::TextField);
    b.scene.composer.handleText("a");
    CHECK(b.text.value() == "a");
    b.press(Key::S, Mods::Ctrl); // with the menus closed
    CHECK(b.log.picked.value() == "zoom save ");
    std::printf("ok: a click on a menu bar leaves the focus in the text\n");
}

void test_bar_keyboard() {
    BarScene b;
    b.press(Key::Tab);
    CHECK(b.scene.composer.focusedNode()->kind == NodeKind::MenuBar);
    b.press(Key::Down);
    CHECK(b.shows("Save"));
    b.press(Key::Right);
    CHECK(b.shows("Zoom") && !b.shows("Save"));
    b.press(Key::Enter);
    CHECK(b.log.picked.value() == "zoom ");
    b.press(Key::Left);
    b.press(Key::Enter);
    b.press(Key::Enter);
    CHECK(b.log.picked.value() == "zoom save ");
    std::printf("ok: the keyboard goes along a menu bar\n");
}

void test_bar_goes_away() {
    BarScene b;
    b.click("File");
    b.barShown = false;
    b.scene.frame();
    CHECK(!b.shows("Save"));
    CHECK(!b.scene.composer.popupNode());
    std::printf("ok: a menu closes when its bar goes away\n");
}

void test_low_window_scrolls() {
    Log log;
    Scene scene(elementRoot([log]() -> Element {
                    std::vector<MenuItem> items;
                    for (int number = 0; number < 30; ++number) {
                        const std::string name = std::to_string(number);
                        items.push_back(MenuItem("Item " + name, log.pick(name)));
                    }
                    return MenuButton("Many", items);
                }),
                300,
                200);
    scene.clickText("Many");
    scene.composer.handleKeyDown(Key::End);
    scene.frame();
    const DrawCall* last = scene.canvas.findText("Item 29");
    CHECK(last && last->rect.y + last->rect.h <= 200);
    scene.clickText("Item 29");
    CHECK(log.picked.value() == "29 ");
    std::printf("ok: a menu taller than the window scrolls\n");
}

void test_failing_action() {
    Scene scene(elementRoot([]() -> Element {
        return MenuButton("Menu", {MenuItem("Fail", [] { throw std::runtime_error("no"); })});
    }));
    scene.clickText("Menu");
    scene.frame();
    scene.clickText("Fail");
    scene.frame();
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.canvas.findText("Fail"));
    std::printf("ok: an action that throws is reported\n");
}

} // namespace

int main() {
    test_shortcut_text();
    test_mouse();
    test_check_mark();
    test_keyboard();
    test_shortcut_while_closed();
    test_context_menu();
    test_bar_mouse();
    test_bar_keeps_focus();
    test_bar_keyboard();
    test_bar_goes_away();
    test_low_window_scrolls();
    test_failing_action();
    std::printf("%d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
