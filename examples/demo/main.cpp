// Miune — interactive demo (expression-tree DSL).
//
// The whole example is this one file: the sections, the screen, and the
// window host at the bottom. Everything is composition-driven, like Compose:
// animations and periodic work live inside the sections as section
// coroutines — `delay()` is the timer equivalent, `withFrameMillis()` the
// per-frame one (see ProgressCard / FramePulse). The window wakes up by itself
// when one of them is due; no state is shared with the window loop.
//
// The theme belongs to the window: the list in the header switches it with
// windowTheme(), and what draws reads currentTheme(). NightRed and HighContrast
// are themes of the demo itself.

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/core/animation.hpp"
#include "miune/core/checkbox.hpp"
#include "miune/core/choice.hpp"
#include "miune/core/dialog.hpp"
#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"
#include "miune/core/menu.hpp"
#include "miune/core/split.hpp"

using namespace miune;
using namespace std::chrono_literals;

// ---------------------------------------------------------------------------
// Sections — each card is its own recomposition boundary. Placing a bare
// zero-argument function in a child list auto-wraps it into a group.
// ---------------------------------------------------------------------------

// Counter with per-section local state (watch, no scope needed).
static Element CounterCard() {
    auto count = watch(0);
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Counter", {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 6)),
        Text("Count: " + std::to_string(count),
             {.font = Font{"Segoe UI", 26, FontWeight::Bold}, .color = currentTheme().primary}),
        Spacer(Modifier{}.size(0, 12)),
        Row(
            {.spacing = 8},
            Modifier{}.fillMaxWidth(),
            Button("-1", Modifier{}.weight(1).clickable([count] { count = count - 1; })),
            Button("+1", Modifier{}.weight(1).clickable([count] { count += 1; })),
            Button("Reset", [count] { count = 0; }, ButtonStyle::Danger, Modifier{}.weight(1))
        )
    );
}

// Bonus toggle with conditional content: `If(cond, then, else)`.
static Element BonusCard() {
    auto enabled = watch(true);
    return Column(
        {.spacing = 8},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Column(
                Text("Bonus features", {.font = currentTheme().labelFont}),
                Text("Conditional content appears when enabled",
                     {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
            ),
            Spacer(Modifier{}.weight(1)),
            Switch(enabled)
        ),
        If(enabled,
           Box(
               Modifier{}.fillMaxWidth().background(currentTheme().success.withAlpha(26))
                         .cornerRadius(10).padding(12),
               Text("Bonus row is visible — conditional composition works.",
                    {.font = currentTheme().captionFont, .color = currentTheme().success})
           ))
    );
}

struct Item {
    int id = 0;
    std::string name;
    bool bought = false;
    bool operator==(const Item&) const = default;
};

// A list with a menu and dialogs: type an item and press Add, tick what is bought.
// A right click on the card opens the same menu; "Clear..." asks first.
static Element ShoppingCard() {
    auto title = watch(std::string("Shopping list"));
    auto items = watch(std::vector<Item>{{1, "Milk"}, {2, "Bread", true}, {3, "Apples"}});
    auto lastId = watch(3);
    auto wanted = watch(std::string());
    auto shown = watch(true);
    auto renaming = watch(false);
    auto clearing = watch(false);
    const auto bought = std::ranges::count_if(items.value(), &Item::bought);
    const std::vector<MenuItem> menu = {
        MenuItem("Rename...", [renaming] { renaming = true; }),
        MenuItem("Show the items", shown),
        MenuDivider(),
        MenuItem("Remove what is bought",
                 [items] {
                     items.update([](auto& all) {
                         std::erase_if(all, [](const Item& item) { return item.bought; });
                     });
                 },
                 {.enabled = bought > 0}),
        MenuItem("Clear...", [clearing] { clearing = true; },
                 {.enabled = !items.value().empty()})};
    return Column(
        {.spacing = 8},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16)
                  .contextMenu(menu),
        Row(
            Modifier{}.fillMaxWidth(),
            Column(
                Text(title.value(), {.font = currentTheme().labelFont}),
                Text(std::format("{} of {} bought", bought, items.value().size()),
                     {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
            ),
            Spacer(Modifier{}.weight(1)),
            MenuButton("List", menu)
        ),
        If(shown,
           Column(
               {.spacing = 2},
               ForEach(items.value(), keyedBy(&Item::id), [items](const Item& item) {
                   return Checkbox(item.bought, item.name, [items, id = item.id](bool on) {
                       items.update([&](auto& all) {
                           std::ranges::find(all, id, &Item::id)->bought = on;
                       });
                   });
               })
           )),
        Row(
            {.spacing = 8},
            Modifier{}.fillMaxWidth(),
            TextField(wanted, Modifier{}.weight(1)),
            Button("Add", [=] {
                if (wanted.value().empty()) {
                    return;
                }
                ++lastId;
                items.update([&](auto& all) { all.push_back({lastId, wanted.value()}); });
                wanted = "";
                shown = true;
            })
        ),
        Dialog(renaming, {.title = "Rename the list", .width = 360},
               TextField(title, Modifier{}.fillMaxWidth()),
               DialogButton("Done", [] {}, {.enabled = !title.value().empty()})),
        Dialog(clearing, {.title = "Clear the list?"},
               Text(std::format("Its {} items can't be brought back.", items.value().size())),
               DialogButton("Cancel"),
               DialogButton("Clear", [items] { items = {}; }, ButtonStyle::Danger))
    );
}

// Animated progress bar — driven from inside the composition by a
// section coroutine (≈ Compose's LaunchedEffect + delay).
static Element ProgressCard() {
    auto progress = watch(0.0f);
    startSectionCoroutine([progress]() -> SectionCoroutine {
        while (true) {
            co_await delay(50);
            float p = progress + 0.012f;
            progress = (p > 1.f) ? 0.f : p;
        }
    });
    return Column(
        {.spacing = 10},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Progress", {.font = currentTheme().labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string((int)(progress * 100.f)) + "%",
                 {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
        ),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(currentTheme().trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(progress).height(10)
                          .background(currentTheme().primary).cornerRadius(5))
        )
    );
}

// Backup size — animateTo() moves the bar, its color and the number to what the
// chosen plan needs, instead of jumping there.
enum class Backup { Settings, Documents, Everything };

static Element BackupCard() {
    const auto backup = watch(Backup::Settings);
    const Theme& theme = currentTheme();
    int gigabytes = 8;
    Color color = theme.success;
    if (backup.value() == Backup::Documents) {
        gigabytes = 46;
        color = theme.primary;
    } else if (backup.value() == Backup::Everything) {
        gigabytes = 93;
        color = theme.danger;
    }
    const auto used = animateTo(gigabytes, 300ms);
    const auto width = animateTo(static_cast<float>(gigabytes) / 100.f, 300ms);
    const auto shade = animateTo(color, 300ms);
    return Column(
        {.spacing = 16},
        Modifier{}.fillMaxWidth().background(theme.surface)
                  .cornerRadius(12).border(theme.border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Backup", {.font = theme.labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string(used.value()) + " of 100 GB", {.color = shade.value()})
        ),
        SegmentedButtons(backup,
                         Option(Backup::Settings, "Settings"),
                         Option(Backup::Documents, "Documents"),
                         Option(Backup::Everything, "Everything")),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(theme.trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(width.value()).height(10)
                          .background(shade.value()).cornerRadius(5))
        )
    );
}

// Marks an item for a moment.
static SectionCoroutine FlashItem(int item, State<int> flash) {
    flash = item;
    co_await delay(1200);
    flash = -1;
}

// What the pane beside the list shows.
static Element ItemDetails(int selected) {
    return Column(
        Modifier{}.fillMaxWidth().padding(12, 8),
        If(selected < 0,
           Text("Nothing selected", {.color = currentTheme().textSecondary}),
           Text("Item " + std::to_string(selected + 1), {.font = currentTheme().titleFont})));
}

// Selectable list, with a divider to drag between it and the details.
static Element ItemList() {
    auto selected = watch(-1);
    auto listWidth = watch(420);
    auto flash = watch(-1);
    startSectionCoroutine(FlashItem, selected, flash);   // again for each selection
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Select an item", {.font = currentTheme().labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text("lazy: 1000 items",
                 {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
        ),
        Spacer(Modifier{}.size(0, 8)),
        // A LAZY list: 1000 items, only the visible window is composed and
        // item nodes are recycled as you scroll.
        SplitRow(
            Modifier{}.fillMaxWidth().height(190),
            Pane(listWidth, {.min = 120}, LazyColumn(
                1000, 32,
                Modifier{}.fillMaxWidth().fillMaxHeight()
                          .background(currentTheme().surface).cornerRadius(8)
                          .border(currentTheme().border),
                [selected](int i) -> Element {
                    const bool sel = selected == i;
                    return Box(
                        Modifier{}.fillMaxWidth().height(32).padding(10, 8)
                                  .background(sel ? currentTheme().primaryLight.withAlpha(70)
                                                  : Colors::transparent)
                                  .cornerRadius(8)
                                  .clickable([selected, i] { selected = i; }),
                        Text("Item " + std::to_string(i + 1) + (sel ? "   (selected)" : ""),
                             {.font = currentTheme().captionFont,
                              .color = sel ? currentTheme().primary : currentTheme().text})
                    );
                }
            )),
            Pane({.min = 140}, ItemDetails(selected))
        ),
        If(flash >= 0,
           Box(
               Modifier{}.fillMaxWidth().padding(8, 6)
                         .background(currentTheme().primary.withAlpha(30))
                         .cornerRadius(6),
               Text("Picked item " + std::to_string(flash + 1) +
                        " — coroutine restarted by the key change",
                    {.font = currentTheme().captionFont, .color = currentTheme().primary})
           )),
        Spacer(Modifier{}.size(0, 4)),
        Text("Each card is its own section — clicking one recomposes only that section.",
             {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
    );
}

// Text input — the field is controlled by a State<std::string>; the greeting
// below reads the same state, so typing recomposes only this card.
static Element NameCard() {
    auto name = watch(std::string(""));
    const std::string n = name;
    return Column(
        {.spacing = 8},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Type your name", {.font = currentTheme().labelFont}),
        TextField(name, Modifier{}.fillMaxWidth()),
        Text(n.empty() ? "Hello, stranger — click the field and type."
                       : "Hello, " + n + "!",
             {.color = n.empty() ? currentTheme().textSecondary : currentTheme().primary})
    );
}

// Multi-line text — word-wraps, Enter adds lines, arrows move the caret.
// The line below reads the same state, so typing recomposes this card. It shows
// the start of the notes, and ends in "…" when there is more.
static Element NotesCard() {
    auto notes = watch(std::string(""));
    const std::string n = notes;
    return Column(
        {.spacing = 8},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Notes (multi-line)", {.font = currentTheme().labelFont}),
        TextArea(notes, Modifier{}.fillMaxWidth().height(90)),
        Text(n.empty() ? "Type, press Enter, use the arrows — 0 chars"
                       : std::format("{} chars: {}", n.size(), n),
             {.font = currentTheme().captionFont,
              .color = currentTheme().textSecondary,
              .maxLines = 1})
    );
}

// Slider — click/drag the track, arrows nudge; the % label reads the same
// state, so dragging recomposes this card.
static Element VolumeCard() {
    auto volume = watch(0.5f);
    return Column(
        {.spacing = 10},
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Volume", {.font = currentTheme().labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string(static_cast<int>(volume * 100.f)) + "%",
                 {.color = currentTheme().primary})
        ),
        Slider(volume, Modifier{}.fillMaxWidth()),
        // A horizontally scrollable strip of swatches (Shift+wheel or a
        // horizontal wheel scrolls it).
        ScrollRow(
            Modifier{}.fillMaxWidth().height(48) // 36 for a swatch, 12 for the scrollbar
                      .background(currentTheme().surface).cornerRadius(8)
                      .border(currentTheme().border),
            For(24, [](int i) -> Element {
                // Distinct, well-spread colors (golden-ratio hash) — visible
                // on BOTH themes (regression: i*41 produced near-black
                // swatches that vanished on the dark surface, looking like
                // holes in the strip). i+1 keeps the first swatch off black.
                const uint32_t c = static_cast<uint32_t>(
                    ((i + 1) * 2654435761u) % 0xFFFFFF);
                return Box(
                    Modifier{}.size(36, 36).cornerRadius(6)
                              .background(Color::fromHex(0xFF000000u | c)),
                    Text(""));
            }))
    );
}

// A tiny dot that pulses with the frame clock (≈ Compose withFrameMillis).
static Element FramePulse() {
    auto t = watch(0.0f);
    startSectionCoroutine([t]() -> SectionCoroutine {
        while (true) {
            long long ms = co_await withFrameMillis();
            t = (float)(ms % 1600) / 1600.f;   // 0..1 sawtooth over 1.6 s
        }
    });
    return Box(
        Modifier{}.size(12, 12).cornerRadius(6)
                  .background(currentTheme().primary.withAlpha((int)(t * 255)))
    );
}

// ---------------------------------------------------------------------------
// Themes — red on black, which keeps the eyes used to the dark, and one with
// colors far apart.
// ---------------------------------------------------------------------------
static Theme NightRed() {
    Theme theme = Theme::Dark();
    theme.background = Color::fromHex(0xFF120808);
    theme.surface = Color::fromHex(0xFF1E0E0E);
    theme.primary = Color::fromHex(0xFFC23B2E);
    theme.primaryDark = Color::fromHex(0xFF9A2C22);
    theme.primaryLight = Color::fromHex(0xFFE0685C);
    theme.text = Color::fromHex(0xFFF0887C);
    theme.textSecondary = Color::fromHex(0xFFA85A52);
    theme.border = Color::fromHex(0xFF4A2020);
    theme.trackOff = Color::fromHex(0xFF4A2020);
    theme.success = Color::fromHex(0xFFD98A5A);
    theme.onPrimary = theme.background;
    return theme;
}

static Theme HighContrast() {
    Theme theme = Theme::Dark();
    theme.background = Colors::black;
    theme.surface = Colors::black;
    theme.primary = Color::fromHex(0xFFFFE600);
    theme.primaryDark = Color::fromHex(0xFFD8C300);
    theme.primaryLight = Color::fromHex(0xFFFFF27A);
    theme.text = Colors::white;
    theme.textSecondary = Colors::white;
    theme.border = Colors::white;
    theme.trackOff = Color::fromHex(0xFF808080);
    return theme;
}

static Element ThemeList() {
    return Dropdown(windowTheme(),
                    Modifier{}.width(150),
                    Option(Theme::System(), "As the system"),
                    Option(Theme::Light(), "Light"),
                    Option(Theme::Dark(), "Dark"),
                    Option(NightRed(), "Night, red"),
                    Option(HighContrast(), "High contrast"));
}

// ---------------------------------------------------------------------------
// Screen — the UI itself.
// ---------------------------------------------------------------------------
static Element MainScreen() {
    return ScrollColumn(
        Modifier{}.fillMaxWidth().fillMaxHeight(),
        Column(
            {.spacing = 12},
            Modifier{}.fillMaxWidth().padding(24),
            Row(
                Modifier{}.fillMaxWidth().padding(0, 0, 0, 4),
                // The text wraps in a narrow window, and the list stays in view.
                Column(
                    Modifier{}.weight(1).padding(0, 0, 16, 0),
                    Title("Miune"),
                    Spacer(Modifier{}.size(0, 4)),
                    Text("A Jetpack-Compose-style declarative UI library for C++ — no lambdas, no scopes",
                         {.color = currentTheme().textSecondary})
                ),
                ThemeList
            ),
            CounterCard,
            BonusCard,
            ShoppingCard,
            NameCard,
            NotesCard,
            VolumeCard,
            ProgressCard,
            BackupCard,
            ItemList,
            Text("Esc to close · Tab to navigate · try the buttons, switch, "
                 "the name field, notes, and the animated bar",
                 {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
        )
    );
}

int main(int argc, char** argv) {
    // --direct2d draws with Direct2D instead of Vulkan.
    Backend backend = Backend::Vulkan;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--direct2d") == 0) backend = Backend::D2D;
        // --screenshot FILE draws the first frame into a PNG file, with no window.
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            return saveScreenshot(elementRoot(MainScreen), 860, 1140, argv[i + 1]) ? 0 : 1;
    }
    return App(
        {.title = "Miune — Declarative UI for C++",
         .width = 860,
         .height = 1140,
         .backend = backend},
        MainScreen
    ).run();
}
