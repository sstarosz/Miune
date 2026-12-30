// Miune — panes with dividers to drag between them: SplitRow and SplitColumn.
#include <algorithm>
#include <cstring>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

struct Note {
    int id;
    std::string title;
    std::string text;
};

static const std::vector<Note> kNotes = {
    {1,
     "Morning walk",
     "Down to the river before breakfast. The path was dry for the first time in a week, and "
     "two herons stood below the bridge. Bring the other shoes next time."},
    {2,
     "Bread that worked",
     "500 g of flour, 350 g of water, 10 g of salt, a spoon of the starter. Folded three times, "
     "then a night in the fridge. Baked for 40 minutes, the first 20 with the lid on."},
    {3,
     "Books to give back",
     "The atlas and the two about gardens. The library closes at six on weekdays and at two on "
     "Saturday."},
    {4, "Window in the hall", "It sticks when it rains. Plane the lower edge in the summer."},
};

static int wordCount(const std::string& text) {
    std::istringstream words(text);
    return static_cast<int>(std::ranges::distance(std::istream_iterator<std::string>(words),
                                                  std::istream_iterator<std::string>()));
}

static Element NoteList(State<int> opened) {
    return ScrollColumn(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(currentTheme().surface).padding(6),
        ForEach(kNotes, keyedBy(&Note::id), [opened](const Note& note) {
            const Theme& theme = currentTheme();
            const bool shown = opened == note.id;
            return Box(Modifier{}
                           .fillMaxWidth()
                           .padding(10, 8)
                           .cornerRadius(6)
                           .background(shown ? theme.primary.withAlpha(36) : Colors::transparent)
                           .clickable([opened, id = note.id] { opened = id; }),
                       Text(note.title, {.maxLines = 1}));
        }));
}

static Element NoteText(const Note& note) {
    const Theme& theme = currentTheme();
    return ScrollColumn(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(theme.surface).padding(16),
        Text(note.title, {.font = theme.titleFont}),
        Spacer(Modifier{}.height(8)),
        Text(note.text));
}

static Element NoteNumbers(const Note& note) {
    return Table({{"In this note"}, {"", TextAlign::End}},
                 {{"Words", std::to_string(wordCount(note.text))},
                  {"Letters and spaces", std::to_string(note.text.size())}},
                 Modifier{}.fillMaxWidth().fillMaxHeight().background(currentTheme().surface));
}

static Element MainScreen() {
    const auto opened = watch(1);
    const auto listWidth = watch(190);
    const auto numbersHeight = watch(100);
    const auto listShown = watch(true);
    const auto numbersShown = watch(true);
    const Note note = *std::ranges::find(kNotes, opened.value(), &Note::id);
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(currentTheme().background),
        MenuBar(Menu("View",
                     {MenuItem("List", listShown, {.shortcut = Mods::Ctrl + Key::L}),
                      MenuItem("Numbers", numbersShown, {.shortcut = Mods::Ctrl + Key::N})})),
        Box(Modifier{}.fillMaxWidth().weight(1),
            SplitRow(
                Pane(listWidth, {.min = 100, .max = 320, .shown = listShown}, NoteList(opened)),
                Pane({.min = 160},
                     SplitColumn(
                         Pane(NoteText(note)),
                         Pane(numbersHeight, {.shown = numbersShown}, NoteNumbers(note)))))));
}

// --direct2d draws with Direct2D instead of Vulkan; --screenshot FILE draws
// the window into a PNG file, with no window.
int main(int argc, char** argv) {
    const bool direct2d = argc > 1 && std::strcmp(argv[1], "--direct2d") == 0;
    if (argc > 2 && std::strcmp(argv[1], "--screenshot") == 0) {
        return saveScreenshot(elementRoot(MainScreen), 640, 400, argv[2]) ? 0 : 1;
    }
    return App(Modifier{}
                   .title("Miune split")
                   .size(640, 400)
                   .backend(direct2d ? Backend::D2D : Backend::Vulkan),
               MainScreen)
        .run();
}
