// Miune — a small notepad with a menu bar.
//
// Each menu is a list of items. The shortcut shown in an item works with the
// menu closed too. A State<bool> in an item is a check mark. A right click
// on the page opens a menu of its own.

#include <cstring>
#include <sstream>
#include <string>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

static const std::string firstNote = "Open a menu above, or right-click here.\n\n"
                                     "Ctrl+S saves, Ctrl+D turns the lights off.";

static std::string CountWords(const std::string& text) {
    std::istringstream words(text);
    std::string word;
    int count = 0;
    while (words >> word) {
        ++count;
    }
    return count == 1 ? "1 word" : std::to_string(count) + " words";
}

static Element Notepad(State<bool> dark) {
    auto note = watch(firstNote);
    auto saved = watch(firstNote);
    auto wordsShown = watch(true);
    auto clearing = watch(false);
    auto about = watch(false);
    const bool changed = note.value() != saved.value();
    const bool empty = note.value().empty();
    const Theme theme = currentTheme();

    const MenuItem clear("Clear...", [clearing] { clearing = true; }, {.enabled = !empty});
    const auto addLine = [note] { note = note.value() + "\nA new line"; };

    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(theme.background),
        Row(
            Modifier{}.fillMaxWidth().background(theme.surface).padding(8, 4),
            MenuButton("File",
                       {MenuItem("Save", [note, saved] { saved = note.value(); },
                                 {.shortcut = Mods::Ctrl + Key::S, .enabled = changed}),
                        MenuItem("Back to the saved text", [note, saved] { note = saved.value(); },
                                 {.shortcut = Mods::Ctrl + Key::R, .enabled = changed}),
                        MenuDivider(),
                        clear},
                       ButtonStyle::Text),
            MenuButton("View",
                       {MenuItem("Word count", wordsShown, {.shortcut = Mods::Ctrl + Key::W}),
                        MenuItem("Dark", dark, {.shortcut = Mods::Ctrl + Key::D})},
                       ButtonStyle::Text),
            MenuButton("Help",
                       {MenuItem("About", [about] { about = true; }, {.shortcut = Key::F1})},
                       ButtonStyle::Text)),
        Row(
            Modifier{}.fillMaxWidth().padding(16, 12),
            Text(changed ? "Not saved" : "Saved",
                 {.color = changed ? theme.danger : theme.textSecondary}),
            Spacer(Modifier{}.weight(1)),
            If(wordsShown, Text(CountWords(note.value()), {.color = theme.textSecondary}))),
        Box(
            Modifier{}.fillMaxWidth().fillMaxHeight().padding(16, 0, 16, 16)
                      .contextMenu({MenuItem("Add a line", addLine),
                                    MenuDivider(),
                                    clear}),
            TextArea(note, Modifier{}.fillMaxWidth().fillMaxHeight())),
        Dialog(clearing, {.title = "Clear the note?"},
               Text("Its " + CountWords(note.value()) + " are removed. The saved text stays."),
               DialogButton("Cancel"),
               DialogButton("Clear", [note] { note = std::string(); }, ButtonStyle::Danger)),
        Dialog(about, {.title = "About", .width = 320},
               Text("A notepad that shows the menus of Miune."),
               DialogButton("Close")));
}

static Element MenusApp() {
    auto dark = watch(false);
    return WithTheme(dark ? Theme::Dark() : Theme::Light(), Section(Notepad, dark));
}

int main(int argc, char** argv) {
    // --direct2d draws with Direct2D instead of Vulkan.
    Backend backend = Backend::Vulkan;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--direct2d") == 0) {
            backend = Backend::D2D;
        }
        // --screenshot FILE draws the first frame into a PNG file, with no window.
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            return saveScreenshot(elementRoot(MenusApp), 640, 400, argv[i + 1]) ? 0 : 1;
        }
    }
    return App(Modifier{}.title("Miune — Menus").size(640, 400).backend(backend), MenusApp).run();
}
