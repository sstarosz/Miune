// The UI of the demo, for the stress tests: sections and a screen that build
// the Element tree (WithTheme + startSectionCoroutine + buttons + switches) with no
// dependency on the Win32 backend, so they run on Linux too. It follows
// examples/demo/main.cpp.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "miune/core/section_coroutine.hpp"
#include "miune/core/element.hpp"

namespace miune { inline namespace v1 {

// ---------------------------------------------------------------------------
// Sections — each card is its own recomposition boundary. Placing a bare
// zero-argument function in a child list auto-wraps it into a group.
// ---------------------------------------------------------------------------

// Counter with per-section local state (watch, no scope needed).
inline Element CounterCard() {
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
inline Element BonusCard() {
    auto enabled = watch(true);
    return Column(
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
            Switch(enabled, Modifier{}.clickable([enabled] { enabled = !enabled; }))
        ),
        If(enabled, Spacer(Modifier{}.size(0, 8))),
        If(enabled,
           Box(
               Modifier{}.fillMaxWidth().background(currentTheme().success.withAlpha(26))
                         .cornerRadius(10).padding(12),
               Text("Bonus row is visible — conditional composition works.",
                    {.font = currentTheme().captionFont, .color = currentTheme().success})
           ))
    );
}

// Animated progress bar — driven from inside the composition by a
// section coroutine (≈ Compose's LaunchedEffect + delay).
inline Element ProgressCard() {
    auto progress = watch(0.0f);
    startSectionCoroutine([progress]() -> SectionCoroutine {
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
            Text("Progress", {.font = currentTheme().labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string((int)(progress * 100.f)) + "%",
                 {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
        ),
        Spacer(Modifier{}.size(0, 10)),
        Box(
            Modifier{}.fillMaxWidth().height(10).background(currentTheme().trackOff).cornerRadius(5),
            Box(Modifier{}.fillMaxWidth(progress).height(10)
                          .background(currentTheme().primary).cornerRadius(5))
        )
    );
}

// Marks an item for a moment.
inline SectionCoroutine FlashItem(int item, State<int> flash) {
    flash = item;
    co_await delay(1200);
    flash = -1;
}

// Selectable list (built inline with For).
inline Element ItemList() {
    auto selected = watch(-1);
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
                         {.font = currentTheme().captionFont,
                           .color = sel ? currentTheme().primary : currentTheme().text})
                );
            }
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
inline Element NameCard() {
    auto name = watch(std::string(""));
    const std::string n = name;
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Type your name", {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 8)),
        TextField(name, Modifier{}.fillMaxWidth()),
        Spacer(Modifier{}.size(0, 8)),
        Text(n.empty() ? "Hello, stranger — click the field and type."
                       : "Hello, " + n + "!",
             {.color = n.empty() ? currentTheme().textSecondary : currentTheme().primary})
    );
}

// Multi-line text — word-wraps, Enter adds lines, arrows move the caret.
// The char counter below reads the same state, so typing recomposes this card.
inline Element NotesCard() {
    auto notes = watch(std::string(""));
    const std::string n = notes;
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Text("Notes (multi-line)", {.font = currentTheme().labelFont}),
        Spacer(Modifier{}.size(0, 8)),
        TextArea(notes, Modifier{}.fillMaxWidth().height(90)),
        Spacer(Modifier{}.size(0, 8)),
        Text("Type, press Enter, use the arrows — " +
                 std::to_string(static_cast<int>(n.size())) + " chars",
             {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
    );
}

// Slider — click/drag the track, arrows nudge; the % label reads the same
// state, so dragging recomposes this card.
inline Element VolumeCard() {
    auto volume = watch(0.5f);
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Volume", {.font = currentTheme().labelFont}),
            Spacer(Modifier{}.weight(1)),
            Text(std::to_string(static_cast<int>(volume * 100.f)) + "%",
                 {.color = currentTheme().primary})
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
inline Element FramePulse() {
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
// Screen — the UI itself. Reads the active theme via currentTheme(); `dark`
// is passed in by value (State copies share storage), so the toggle in the
// header flips it and the whole screen re-themes.
// ---------------------------------------------------------------------------
inline Element MainScreen(State<bool> dark) {
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight()
                  .background(currentTheme().background).padding(24),
        Row(
            Modifier{}.fillMaxWidth(),
            Column(
                Text("Miune", {.font = currentTheme().titleFont}),
                Spacer(Modifier{}.size(0, 4)),
                Text("A Jetpack-Compose-style declarative UI library for C++ — no lambdas, no scopes",
                     {.color = currentTheme().textSecondary})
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
        Text("Esc to close · Tab to navigate · try the buttons, switch, "
             "the name field, notes, and the animated bar",
             {.font = currentTheme().captionFont, .color = currentTheme().textSecondary})
    );
}

// ---------------------------------------------------------------------------
// App root — establishes the theme for everything below, exactly like
// Compose's MaterialTheme { } wrapping the app content.
// ---------------------------------------------------------------------------
inline Element MiuneApp() {
    auto dark = watch(false);
    return WithTheme(dark ? Theme::Dark() : Theme::Light(),
                     Section(MainScreen, dark));
}

}} // namespace miune::v1
