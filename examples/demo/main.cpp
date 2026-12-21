// Miune â€” interactive demo (expression-tree DSL).
//
// The whole example is this one file: the sections, the screen, and the
// window host at the bottom. Everything is composition-driven, like Compose:
// animations and periodic work live inside the sections as LaunchedEffect
// coroutines â€” `delay()` is the timer equivalent, `withFrameMillis()` the
// per-frame one (see ProgressCard / FramePulse). The window wakes up by itself
// when one of them is due; no state is shared with the window loop.
//
// The theme wraps the app root exactly like Compose's MaterialTheme { }:
// MiuneApp establishes it with WithTheme(theme, ...) and MainScreen below it
// just reads currentTheme(). The dark-mode toggle flips the theme for the
// whole screen.

#include <cstring>
#include <functional>
#include <memory>
#include <string>

#include "miune/backend/win32/app.hpp"
#include "miune/backend/win32/offscreen.hpp"
#include "miune/core/effect.hpp"
#include "miune/core/element.hpp"

using namespace miune;

// ---------------------------------------------------------------------------
// Sections â€” each one is its own recomposition boundary. Placing a bare
// zero-argument function in a child list auto-wraps it into a group.
// ---------------------------------------------------------------------------

// Counter with per-section local state (rememberState, no scope needed).
static Element CounterCard() {
    auto count = rememberState(0);
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Counter", currentTheme().label),
        Spacer(Modifier{}.size(0, 6)),
        Text("Count: " + std::to_string(count), Font{"Segoe UI", 26, FontWeight::Bold},
             currentTheme().primary),
        Spacer(Modifier{}.size(0, 12)),
        Row(
            Modifier{}.fillMaxWidth(),
            Button("-1", Modifier{}.weight(1).clickable([count] { count = count - 1; })),
            Spacer(Modifier{}.size(8, 0)),
            Button("+1", Modifier{}.weight(1).clickable([count] { count = count + 1; })),
            Spacer(Modifier{}.size(8, 0)),
            Button("Reset", Modifier{}.weight(1).clickable([count] { count = 0; }),
                   currentTheme().danger)
        )
    );
}

// Bonus toggle with conditional content: `If(cond, then, else)`.
static Element BonusCard() {
    auto enabled = rememberState(true);
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Column(
                Text("Bonus features", currentTheme().label),
                Text("Conditional content appears when enabled",
                     currentTheme().caption, currentTheme().textSecondary)
            ),
            Spacer(Modifier{}.weight(1)),
            Switch(enabled, Modifier{}.clickable([enabled] { enabled = !enabled; }))
        ),
        If(enabled, Spacer(Modifier{}.size(0, 8))),
        If(enabled,
           Box(
               Modifier{}.fillMaxWidth().background(currentTheme().success.withAlpha(26))
                         .cornerRadius(10).padding(12),
               Text("Bonus row is visible â€” conditional composition works.",
                    currentTheme().caption, currentTheme().success)
           ))
    );
}

// Animated progress bar â€” driven from inside the composition by a
// LaunchedEffect coroutine (â‰ Compose's LaunchedEffect + delay).
static Element ProgressCard() {
    auto progress = rememberState(0.0f);
    LaunchedEffect(0, [progress]() -> Effect {
        while (true) {
            co_await delay(50);
            float p = progress + 0.012f;
            progress = (p > 1.f) ? 0.f : p;
        }
    });
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Progress", currentTheme().label),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string((int)(progress * 100.f)) + "%",
                 currentTheme().caption, currentTheme().textSecondary)
        ),
        Spacer(Modifier{}.size(0, 10)),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(currentTheme().trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(progress).height(10)
                          .background(currentTheme().primary).cornerRadius(5))
        )
    );
}

// Selectable list (built static with For).
static Element ItemList() {
    auto selected = rememberState(-1);
    auto flash = rememberState(-1);
    // Restart when the selection changes: a keyed LaunchedEffect (â‰ Compose).
    LaunchedEffect(selected, [selected, flash]() -> Effect {
        flash = (int)selected;
        co_await delay(1200);
        flash = -1;
    });
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Select an item", currentTheme().label),
            Spacer(Modifier{}.weight(1)),
            Text("lazy: 1000 items", currentTheme().caption,
                 currentTheme().textSecondary)
        ),
        Spacer(Modifier{}.size(0, 8)),
        // A LAZY list: 1000 items, only the visible window is composed and
        // item nodes are recycled as you scroll.
        LazyColumn(
            Modifier{}.fillMaxWidth().height(190)
                      .background(currentTheme().surface).cornerRadius(8)
                      .border(currentTheme().border),
            1000, 32,
            [selected](int i) -> Element {
                const bool sel = selected == i;
                return Box(
                    Modifier{}.fillMaxWidth().height(32).padding(10, 8)
                              .background(sel ? currentTheme().primaryLight.withAlpha(70)
                                              : Colors::transparent)
                              .cornerRadius(8)
                              .clickable([selected, i] { selected = i; }),
                    Text("Item " + std::to_string(i + 1) + (sel ? "   (selected)" : ""),
                         currentTheme().caption,
                         sel ? currentTheme().primary : currentTheme().text)
                );
            }
        ),
        If(flash >= 0,
           Box(
               Modifier{}.fillMaxWidth().padding(8, 6)
                         .background(currentTheme().primary.withAlpha(30))
                         .cornerRadius(6),
               Text("Picked item " + std::to_string(flash + 1) +
                        " â€” effect restarted by the key change",
                    currentTheme().caption, currentTheme().primary)
           )),
        Spacer(Modifier{}.size(0, 4)),
        Text("Each section is its own composable â€” clicking one recomposes only that section.",
             currentTheme().caption, currentTheme().textSecondary)
    );
}

// Text input â€” the field is controlled by a State<std::string>; the greeting
// below reads the same state, so typing recomposes only this card.
static Element NameCard() {
    auto name = rememberState(std::string(""));
    const std::string n = name;
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Type your name", currentTheme().label),
        Spacer(Modifier{}.size(0, 8)),
        TextField(name, Modifier{}.fillMaxWidth()),
        Spacer(Modifier{}.size(0, 8)),
        Text(n.empty() ? "Hello, stranger â€” click the field and type."
                       : "Hello, " + n + "!",
             currentTheme().body,
             n.empty() ? currentTheme().textSecondary : currentTheme().primary)
    );
}

// Multi-line text â€” word-wraps, Enter adds lines, arrows move the caret.
// The char counter below reads the same state, so typing recomposes this card.
static Element NotesCard() {
    auto notes = rememberState(std::string(""));
    const std::string n = notes;
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Notes (multi-line)", currentTheme().label),
        Spacer(Modifier{}.size(0, 8)),
        TextArea(notes, Modifier{}.fillMaxWidth().height(90)),
        Spacer(Modifier{}.size(0, 8)),
        Text("Type, press Enter, use the arrows â€” " +
                 std::to_string(static_cast<int>(n.size())) + " chars",
             currentTheme().caption, currentTheme().textSecondary)
    );
}

// Slider â€” click/drag the track, arrows nudge; the % label reads the same
// state, so dragging recomposes this card.
static Element VolumeCard() {
    auto volume = rememberState(0.5f);
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Volume", currentTheme().label),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string(static_cast<int>(volume * 100.f)) + "%",
                 currentTheme().body, currentTheme().primary)
        ),
        Spacer(Modifier{}.size(0, 10)),
        Slider(volume, Modifier{}.fillMaxWidth()),
        Spacer(Modifier{}.size(0, 10)),
        // A horizontally scrollable strip of swatches (Shift+wheel or a
        // horizontal wheel scrolls it).
        ScrollRow(
            Modifier{}.fillMaxWidth().height(44)
                      .background(currentTheme().surface).cornerRadius(8)
                      .border(currentTheme().border),
            For(24, [](int i) -> Element {
                // Distinct, well-spread colors (golden-ratio hash) â€” visible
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

// A tiny dot that pulses with the frame clock (â‰ Compose withFrameMillis).
static Element FramePulse() {
    auto t = rememberState(0.0f);
    LaunchedEffect(0, [t]() -> Effect {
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
// Screen â€” the UI itself. Reads the active theme via currentTheme(); `dark`
// is passed in by value (State copies share storage), so the toggle in the
// header flips it and the whole screen re-themes.
// ---------------------------------------------------------------------------
static Element MainScreen(State<bool> dark) {
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight()
                  .background(currentTheme().background).padding(24),
        Row(
            Modifier{}.fillMaxWidth(),
            Column(
                Text("Miune", currentTheme().title),
                Spacer(Modifier{}.size(0, 4)),
                Text("A Jetpack-Compose-style declarative UI library for C++ â€” no lambdas, no scopes",
                     currentTheme().body, currentTheme().textSecondary)
            ),
            Spacer(Modifier{}.weight(1)),
            Switch(dark, Modifier{}.clickable([dark] { dark = !dark; }))
        ),
        Spacer(Modifier{}.size(0, 16)),
        CounterCard,
        Spacer(Modifier{}.size(12, 0)),
        BonusCard,
        Spacer(Modifier{}.size(12, 0)),
        NameCard,
        Spacer(Modifier{}.size(12, 0)),
        NotesCard,
        Spacer(Modifier{}.size(12, 0)),
        VolumeCard,
        Spacer(Modifier{}.size(12, 0)),
        ProgressCard,
        Spacer(Modifier{}.size(12, 0)),
        ItemList,
        Spacer(Modifier{}.size(12, 0)),
        Text("Esc to close Â· Tab to navigate Â· try the buttons, switch, "
             "the name field, notes, and the animated bar",
             currentTheme().caption, currentTheme().textSecondary)
    );
}

// ---------------------------------------------------------------------------
// App root â€” establishes the theme for everything below, exactly like
// Compose's MaterialTheme { } wrapping the app content.
// ---------------------------------------------------------------------------
static Element MiuneApp() {
    auto dark = rememberState(false);
    return WithTheme(dark ? Theme::Dark() : Theme::Light(),
                     Composable(MainScreen, dark));
}

int main(int argc, char** argv) {
    // --vulkan runs the Vulkan backend instead of Direct2D.
    Backend backend = Backend::D2D;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--vulkan") == 0) backend = Backend::Vulkan;
        // --screenshot FILE draws the first frame into a PNG file, with no window.
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            return saveScreenshot(elementRoot(MiuneApp), 860, 1140, argv[i + 1]) ? 0 : 1;
    }
    return App(
        Modifier{}.title("Miune â€” Declarative UI for C++")
                  .size(860, 1140)
                  .backend(backend),
        MiuneApp
    ).run();
}
