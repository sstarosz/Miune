# Miune

A **Jetpack-Compose-style declarative UI library for C++23**, with a
native window on Windows and Linux that Vulkan draws (on Windows, Direct2D where there is no
Vulkan).

<img src="docs/images/examples/example-demo.png" alt="The Miune demo: counter, toggle, progress, text field, notes, list and slider cards" width="430">

> **Status:** 0.2 in development (`main` says 0.2.0-dev), an early release. It opens
> windows on Windows and on Linux with Wayland. The API may change between 0.x versions.

Build UI by *composing* small functions instead of mutating a widget tree.
State is observable: when a MutableState you read changes, **only the
sections that read it are re-run** (recomposition), the emitted nodes are
reconciled, and the window repaints — but only if something actually changed,
so an idle window costs **zero** GPU work.

## Features

- **Declarative composition** — UI is a function of state:
  ```cpp counter
  Element Counter() {
      auto count = watch(0);
      return Column(
          Modifier{}.padding(16),
          Text("Count: " + std::to_string(count), {.font = Font{"Segoe UI", 24, FontWeight::Bold}}),
          Button("+1", [count] { count = count + 1; }));
  }
  ```
- **Observable state** — `watch(v)` returns a
  `State<T>` handle that acts as its value: `count` reads it, `count = count + 1`
  or `count += 1` writes it. Reads
  inside a section register dependencies; writes invalidate exactly those
  groups.
- **Targeted recomposition** — a state write re-runs only the groups that
  read it; parents and siblings are untouched (verified by tests).
- **Grouped composition** — every section is its own recomposition
  boundary; `keep` keeps an object in it.
- **Reconciliation** — nodes are matched positionally (+ optional
  `Modifier.key(...)`) and reused across recomposition, preserving
  interaction state (hover/pressed).
- **Conditional content** — `if`/loops inside sections work; groups that
  disappear are deactivated and their nodes released.
- **Modifiers** — `padding`, `size`, `background`, `border`, `cornerRadius`,
  `clickable`, `hoverBackground`, `onHover`, `pointerInput`, `onKey`, `shortcut`,
  `align`, `weight`, `fillMaxWidth`, `fillMaxHeight`, `key`.
- **Hover** — `hoverBackground(color)` shows a background while the pointer is
  over an element or its children; `onHover(fn)` tells the app, with true when
  the pointer comes and false when it goes. No pointer handler is needed:
  ```cpp hover
  Row(Modifier{}.fillMaxWidth()
          .hoverBackground(mark.withAlpha(40))
          .onHover([marked, id](bool over) { marked = over ? id : ""; }),
      Text(name), Text(value))
  ```
- **Spacing** — `{.spacing = 8}` keeps the children of a `Row` or a `Column` that far
  apart. An `If` that shows nothing leaves no gap. The `Modifier` goes after it:
  ```cpp spacing
  Column({.spacing = 8},
         Modifier{}.padding(16),
         Text("Name"),
         TextField(name),
         If(!name.value().empty(), Text("Hello, {}", name)))
  ```
- **Layers** — `Box` stacks its children, later ones on top, and each sits
  where its `align(Alignment::...)` puts it: `TopStart` ... `BottomEnd`. A small
  control in the corner of a chart is one more child. The top one gets the
  clicks on it, and the chart gets the rest:
  ```cpp layers
  Box(Modifier{}.weight(1).fillMaxHeight(),
      LinePlot(series, Modifier{}.fillMaxWidth().fillMaxHeight()),
      Button("Grid", Modifier{}.align(Alignment::TopEnd).clickable(toggleGrid)))
  ```
  In a `Row` only the vertical part of an `Alignment` counts, and in a `Column`
  only the horizontal one.
- **Buttons** — a label and an action, `Button("Play", play)`, in one of four
  looks: `ButtonStyle::Primary` (filled, the default), `Secondary` (outlined),
  `Text` (the label only) or `Danger` (red). `{.selected = on}` keeps a button lit, such as the
  current mode; `{.enabled = false}` dims it and ignores clicks:
  ```cpp buttons
  Row(Button("Play", play),
      Button("Step", step, ButtonStyle::Secondary),
      Button("Follow ship", follow, {.style = ButtonStyle::Secondary, .selected = following}),
      Button("Save", save, {.enabled = changed}))
  ```
  `Button(label, Modifier)` with `clickable` works too.
- **Grid** — items in rows that wrap, for a gallery of cards: as many columns
  as fit, each at least `minCellWidth` wide, sharing the width. Each row is as
  tall as its tallest item. In a `ScrollColumn` it scrolls:
  ```cpp grid
  ScrollColumn(Modifier{}.fillMaxWidth().weight(1),
               Grid({.minCellWidth = 220, .spacing = 12},
                    ForEach(ships, keyedBy(&Ship::id), ShipCard)))
  ```
- **SidePanel** — a panel at the edge of the window that folds into a bar. The
  bar stays at the edge with the title on it, and a click on it opens or
  closes the panel. Docked (the default), the open panel takes room from the
  content; `.mode = SidePanelMode::Overlay` opens it over the content, which is
  dimmed, and a click there or Escape folds it back; Tab then stays in the
  panel. The focus moves into the panel as it opens, and back to the bar as it
  closes. It slides out of the bar and back in, in 150 ms. `.edge = Edge::Left`
  puts it on the left:
  ```cpp side-panel
  Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
      Content(Modifier{}.weight(1)),
      SidePanel(settingsOpen, {.title = "Settings", .width = 260}, SettingsForm))
  ```
  Content with parameters gets them after it, as in `Section`:
  ```cpp side-panel-with-arguments
  SidePanel(settingsOpen, {.title = "Settings"}, UnitsForm, units)
  ```
- **SplitRow** and **SplitColumn** — panes with a divider to drag between them.
  Each pane has its size in a `State<int>`, except the one that takes the rest,
  also when the window grows. A program with no such pane, or two, does not
  compile. A split can be in a pane of another one:
  ```cpp split
  auto listWidth = watch(220);
  auto logHeight = watch(120);
  return SplitRow(Pane(listWidth, {.min = 140, .max = 400}, FileList),
                  Pane(SplitColumn(Pane(Editor),
                                   Pane(logHeight, Log))));
  ```
  In a window too small for them the panes shrink, and come back as they were.
  `Pane(logHeight, {.shown = logShown}, Log)` comes and goes with a `State<bool>` or
  any other `bool`, and keeps its size.
  Tab goes to a divider; the arrow keys, Home and End move it.
- **Checkbox** — a box with a check mark and its label; a click on either, or
  Space, toggles it. For options to include, such as which runs to show:
  ```cpp checkbox
  Checkbox(showModel, "Show model"),
  Checkbox(run.shown, run.name, [id](bool on) { sim.send(ShowRun{id, on}); }),
  Checkbox(smoothing, "Smoothing", {.enabled = hasData})
  ```
- **Dialog** — a question or a form over the window, to answer first. It can stand
  next to the button that opens it, and takes no room there, not even `spacing`. Nothing behind it
  takes the mouse or a key; every button closes it, and so does Escape. The focus
  moves into it and back. A content that is too tall scrolls:
  ```cpp dialog
  Button("Delete route...", [asking] { asking = true; }),
  Dialog(asking,
         {.title = "Delete the route?"},
         Text("It has 14 waypoints. This can't be undone."),
         DialogButton("Cancel"),
         DialogButton("Delete", deleteRoute, ButtonStyle::Danger))
  ```
- **Menu bar** — the menus of a window, in a strip at its top. While one is open,
  the pointer and the Left and Right keys go to the next. A click on it leaves
  the focus in the text:
  ```cpp menu-bar
  MenuBar(Menu("File",
               {MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S}),
                MenuItem("Close", close)}),
          Menu("View", {MenuItem("Show grid", gridShown)}))
  ```
- **Menus** — `MenuButton` opens a menu below it, and `Modifier::contextMenu` one on
  a right click, the menu key or Shift+F10. A shortcut is written once: the menu
  shows it and it works while the menu is closed (for a context menu, while its
  element has the focus). An item with a `State<bool>` has a check mark:
  ```cpp menus
  MenuButton("Route",
             {MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S, .enabled = changed}),
              MenuItem("Show grid", gridShown),
              MenuDivider(),
              MenuItem("Delete...", askDelete)}),
  Text(name, Modifier{}.contextMenu({MenuItem("Rename...", rename)}))
  ```
- **NumberField** — a number with its unit and range. Typing writes the value
  once the text is a number in the range; until then the field is outlined in
  the danger color, with what is wrong below it. Up and Down step it:
  ```cpp number-field
  NumberField(rate, {.unit = "°/s", .min = 1, .max = 10, .step = 0.5}),
  NumberField(sim.gain(), [](double g) { sim.send(SetGain{g}); }, {.decimals = 3})
  ```
- **Long text** — `Text` wraps between words, or after a hyphen or a slash,
  where its width is limited, as in a `Column`. In a `Row` that is full the widest
  texts wrap first, and buttons keep their size. A `weight` puts what follows at
  the end of the row. `maxLines` cuts the text, and the last line ends in "…".
  `align` moves each line within the text, so give it room with `fillMaxWidth()`:
  ```cpp long-text
  Row(Text(file.name, {.maxLines = 1}, Modifier{}.weight(1)), Text(file.size)),
  Text(file.size, {.align = TextAlign::Center}, Modifier{}.fillMaxWidth()),
  Text(note, {.color = currentTheme().textSecondary, .maxLines = 2})
  ```
  A no-break space (`\u00a0`) keeps a number with its unit: `"12\u00a0kn"`.
- **Filling the rest** — in a `Column` with a bounded height, a child with
  `fillMaxHeight()` takes the height left below the children before it; in a
  `Row`, `fillMaxWidth()` takes the width left. Children that size themselves
  keep their size, also past the end. `weight` shares out what is left after all
  of them.
- **Layout** — Compose-style two-pass measure/place with `Constraints`;
  `Column` / `Row` (with `weight` distribution) / `Box` / `Text` /
  `Button` / `Grid` / `SplitRow` / `SplitColumn` / `Spacer` / `Switch` / `TextField` / `TextArea` /
  `ScrollColumn` / `ScrollRow` / `LazyColumn` / `Slider` / `Dropdown` /
  `SegmentedButtons` / `RadioGroup` / `DrawArea` / `LinePlot`.
- **Input** — hit-testing from the layout tree, hover/press visual states,
  click callbacks, mouse-capture semantics, mouse-wheel scrolling, **Tab
  focus traversal** (Tab / Shift+Tab cycles focus through text widgets and
  clickables, Enter / Space activate the focused button or switch), focused
  single-line text (`TextField`) and multi-line text (`TextArea`) with
  keyboard editing (typing, backspace/delete, arrows, home/end, UTF-8 aware,
  selection, auto-scrolling caret, click-to-place), and word-wrapping text
  areas that scroll vertically.
- **Section threads** — `startSectionThread(f)` starts a thread that ends with its section,
  `prepareSectionThread(f)` one that waits for `startThread()`; the section shows what
  the thread publishes.
- **Threads** — `CrossThreadState<T>` can be written on any thread and wakes the
  window; `App::post(fn)` runs a function on the UI thread.
- **Performance** — drawn by the GPU (Vulkan or Direct2D), cached glyphs and shapes,
  repaint only when dirty, DPI-aware (logical DIPs).
- **Headless tests** — assertions covering state, recomposition,
  reconciliation, layout, input, coroutines, and draw order (no GPU required),
  in `tests/unit`.
- **Randomized fuzzer** — `miune_fuzz_tests` drives a complex UI (conditional
  sections, keyed lists, coroutines, mouse input) with a deterministic RNG,
  interleaving state writes, input events, and coroutine ticks, and asserts
  engine invariants after every pass (no error reports, bounded node/group
  counts, stable `keep` objects). Runs in `ctest` and under ASan/UBSan in
  CI; stress it locally with
  `build\tests\Release\miune_fuzz_tests.exe --iterations 200000 --seed 7 --sections 32`.
- **Visual/golden tests** — `visual_tests` renders scenes with a software
  rasterizer (no GPU, no window) and compares pixels against PNG goldens in
  `tests\visual\golden` (run `miune_visual_tests --update` from the repo root to regenerate).
  Catches "the state changed but the pixels didn't" regressions.
- **Live-window probe** — `python tools\window_probe.py` drives the REAL
  windowed demo (Direct2D + DirectWrite) through its message queue and
  asserts on real pixels: the empty field's height, the caret advancing past
  a trailing space, and drag selection (pure ctypes, no external packages).

## Building

Requirements: Visual Studio 2022 or newer (MSVC toolchain), Ninja, CMake 3.25+,
vcpkg with the `VCPKG_ROOT` environment variable set, and the Vulkan SDK for
the Vulkan canvas, which draws an app's window (when the SDK is missing it is
skipped with a warning, and Direct2D draws).

The presets use the *Ninja Multi-Config* generator, which needs the MSVC
environment: run the commands below from an "x64 Native Tools Command Prompt",
or use VS Code with CMake Tools (it sets the environment up from the preset).

```bat
cmake --preset default            rem configure into build\
cmake --build --preset default    rem Release build: library, tests, demo
ctest --preset default            rem run all tests
build\examples\Release\miune_demo.exe          rem the demo (add --direct2d for Direct2D)
```

Other presets: `debug` (build/test), `asan` (MSVC AddressSanitizer), and
`linux`. On Linux, text needs fontconfig, FreeType and HarfBuzz, and the window needs Wayland,
libdecor and xkbcommon. On Fedora:
`sudo dnf install vulkan-loader-devel vulkan-headers fontconfig-devel freetype-devel harfbuzz-devel wayland-devel wayland-protocols-devel libdecor-devel libxkbcommon-devel`.
The demo is then `build-linux/examples/miune_demo`.

Repository layout:

```
include/miune/      public headers (miune.hpp umbrella, core/, backend/)
src/backend/        win32/ (window, Direct2D canvas), wayland/ (window) and vulkan/ (Vulkan canvas)
tests/              unit/, stress/, visual/ (+ golden/), backend/, consumer/, benchmark/
examples/           demo/, drawing/, live/: one self-contained main.cpp each, with pictures
                    in examples/README.md
tools/              Python dev scripts (window probe, shader embedding)
cmake/              package config, warnings, version header template
docs/               consuming.md, api-comparison.md
```

The demo shows a live counter, a toggle with conditional content, an animated
progress bar, a frame-clock pulse, and a selectable list — all animation and
periodic work runs as [section coroutines](#quick-tour-of-the-api) inside the composition, so
`main()` is just configuration plus the root.

## Quick tour of the API

Everything is built from plain expressions: widgets are functions that return an
`Element`, and containers take their children as arguments.

```cpp quick-tour
#include <miune/app.hpp>
#include <miune/miune.hpp>
using namespace miune;

static Element ClickCounter() {   // a section: redraws on its own
    auto count = watch(0);
    return Column(
        {.spacing = 8},
        Text("Clicked {} times", count),
        Row(
            {.spacing = 8},
            Modifier{}.fillMaxWidth(),
            Button("-1", [count] { count = count - 1; }, ButtonStyle::Secondary,
                   Modifier{}.weight(1)),
            Button("+1", [count] { count = count + 1; }, Modifier{}.weight(1))),
        If(count > 3, Text("More than three!")));   // conditional content
}

static Element Screen() {
    return Column(
        Modifier{}.fillMaxWidth().padding(24),
        Text("Hello Miune",
             {.font = Font{"Segoe UI", 26, FontWeight::Bold}, .color = Colors::primary}),
        ClickCounter);                              // placed by name
}

int main() {
    return App(
        {.title = "My App", .width = 640, .height = 480},   // the window
        Screen                                              // the root section
    ).run();
}
```

The window's settings are `AppOptions`: `title`, `width` and `height`, `theme`, `backend`,
`timerIntervalMs` and `onError`. The root is any section (function name, lambda, pre-built
`Element`, or adapted `RootFn`).

Rules of the road:

- Widgets are plain functions returning `Element`; containers take their
  children as arguments.
- A function without arguments, placed by its name in a child list, is a
  [section](#sections). So `ClickCounter,` == `Section(ClickCounter)`.
  `Section(fn)` is still available where a ternary needs an `Element` on
  both sides, e.g. `show ? Section(Details) : Element::none()`.
- Conditional content is `If(cond, then, else)` — the `else` branch is
  optional (`If(cond, A)` shows nothing when false), and branches may be
  section functions (`If(show, ClickCounter)`). `If` only shows or hides: a ready element is
  built before `If` decides. A value that may be missing gets a plain `if` in its section:
  ```cpp value-that-may-be-missing
  // WRONG: reads the name also when there is no ship
  Element Wrong(State<std::optional<Ship>> ship) {
      return If(ship.value().has_value(), Text("{}", ship.value()->name));
  }

  // RIGHT: ShipPanel in a container is Section(ShipPanel, ship)
  static Element ShipPanel(State<std::optional<Ship>> ship) {
      if (!ship.value()) return Text("No ship");
      return Text("{}", ship.value()->name);
  }
  ```
- A list has one row for each item, and says what identifies a row:
  `ForEach(ships, keyedBy(&Ship::id), ShipRow)`. Each row is a section, and what it keeps
  follows the key when the list changes. The key is a number, an enum or a text. Without a key
  it does not compile, and two items with the same key are an error. A lambda for a row captures
  by value, as the row redraws on its own.
  Choose or sort the items first, with standard ranges:
  ```cpp list-of-chosen-items
  Column(ForEach(ships.value() | std::views::filter(IsMoving), keyedBy(&Ship::id), ShipRow))
  ```
- `For(count, fn)` repeats an element a number of times. Its number is its key.
- A container does not take a `std::vector<Element>`: a list is always a `ForEach` or a `For`.
- `watch`, `keep` and `keepResultOf` keep something for as long as the section
  is on the screen: see [What a section keeps](#what-a-section-keeps).
- **Section coroutines:** `startSectionCoroutine(fn, args...)` runs a C++20 coroutine on the UI thread for as
  long as the section is on the screen, or until an `if` around the call turns off:
  ```cpp section-coroutine
  SectionCoroutine ShowForAMoment(int item, State<int> shown) {
      shown = item;
      co_await delay(1200);
      shown = -1;
  }
  ```
  ```cpp start-section-coroutine
  startSectionCoroutine(ShowForAMoment, selected, shown);   // again for each new selected
  ```
  It starts again when an argument changes. `selected` is a `State<int>` for an `int`, so its value
  counts; `shown` goes in as the state itself, so the coroutine can write it. A lambda works too.
  `co_await delay(ms)` waits, and `co_await withFrameMillis()` or `withFrameNanos()` waits for the
  next frame. The window goes on meanwhile, and wakes up by itself when a coroutine is due; set
  `.timerIntervalMs` only if you want a fixed tick instead. Slow work in it holds up the window: use a [section thread](#threads-that-belong-to-a-section) for that.
- **State scoping** — UI state lives in its section via
  `watch(...)` (e.g. a counter's value). With coroutines inside the
  composition (`startSectionCoroutine`/`delay`/`withFrameMillis`) there is usually
  nothing left to share — `main()` is just config + root. If code outside
  the composition must write UI state, declare that state in `main()`, as in
  `const State<int> depth{0};`, and pass
  it in with `Section(fn, args...)` — `State` copies share the same
  storage, so reads and writes propagate both ways. On another thread, use a
  [`CrossThreadState`](#data-from-other-threads). There is no
  global state: what the whole app needs goes in the top section, which passes it down. Stateless components take plain values.
- The only lambdas left are `clickable(...)` event handlers, `For`/`If`
  factory callbacks, and the blocks of `startSectionCoroutine` — capture state by
  value (State handles are cheap copies that share the same storage). No
  `mutable` needed: a captured `State` can be written.
- `elementRoot` reuses the exact `emit`/`scopedContent`/`section` machinery,
  so targeted recomposition, `keep`, reconciliation, and dependency
  tracking behave identically (verified by `tests/unit/dsl_tests.cpp`). It also has
  an argument form — `App({}, elementRoot(MainScreen, passes, groups, ...))`
  — so `main()` needs no lambda wrapper for the root.

Demo: `miune_demo` · tests: `ctest --preset default -R dsl_tests`

## The order of arguments

Every element takes them in the same order: what it shows, its options, a
`Modifier`, then its children. Options and `Modifier` can be left out:

```cpp argument-order
Column(Modifier{}.padding(16),                                  // children: Modifier before them
       Text("Name", {.maxLines = 1}, Modifier{}.fillMaxWidth()),   // no children: Modifier last
       Slider(speed, {.min = 0, .max = 4}, Modifier{}.width(200)),
       Button("Reset", reset, ButtonStyle::Danger))
```

## Text and headings

```cpp text-and-headings
Column(Title("Device"),                                         // the theme's title font
       Text("Connected"),                                       // the theme's body font
       Text("{:.1f} °C at {} V", now.celsius, now.volts),       // values, as in std::format
       Text("Too hot", {.color = Colors::danger}));             // another font or color
```

The compiler checks the format: a wrong or a missing value does not compile. A text with no
values after it is shown as it is, so `Text(name)` is safe for a name with braces in it.

## Reading and changing a state

A `State` acts as the value in it:

```cpp reading-a-state
Text("Clicked {} times", count);                 // reads it
count = count + 1;                               // writes it, and redraws who read it
count += 1;                                      // the same; -=, ++ and -- work too
const Track& now = track;                        // looks at a large value, no copy
```

Each of these has a word too, for a member of the value or where a word is clearer:

```cpp words-of-a-state
Text(track.value().name);                        // looks at the value, no copy
choice.set(Choice{.speed = 4});                  // writes a new value
choice.update([](Choice& c) { c.speed = 5; });   // changes a part, in place
const Choice mine = choice.copy();               // a copy to keep
```

- **A reference** from `value()` or `const Track& now = track;` is good until the next write.
- **`auto now = count;`** is a second handle to the same state, not its value. Write
  `const int now = count;` for the value.
- **A `CrossThreadState`** is read only with `copy()`, and written with `=`, `+=`, `-=`, `++`, `--` and
  `update`, each in one step.
  Another thread may write it at any moment, so `view.value()`, `if (view)` and `view + 1` do
  not compile. A copy of a small value costs little; keep a large one in a
  `CrossThreadState<std::shared_ptr<const T>>`.
- **Another thread** that writes a `State` on the screen gets a `std::logic_error`. A value that
  other threads write is a `CrossThreadState`, or `watchAcrossThreads()`.

## Sections

A **section** is a function that returns an `Element`. Everything you write yourself, from a
row to a whole screen, is one.

- Sections can contain other sections.
- Each section has its own state.
- A section redraws when a state it reads changes.
- A section can redraw without redrawing its parent. The sections inside it redraw with it, and
  keep their state.
- [Threads](#threads-that-belong-to-a-section) belong to the section that makes them.
- Everything a section keeps lives until the section is removed.
- Calling a function directly keeps you in the current section.

```cpp sections
Element Counter() {
    const auto count = watch(0);
    return Button("+1", [count] { ++count; });
}

Element Greeting(std::string name) { return Text("Hello {}", name); }

Element Screen() {
    return Column(Counter,                      // no arguments: place it by name
                  Section(Greeting, "world"));  // with arguments
}
```

`Counter` and `Greeting` are sections inside `Screen`, so a click runs only `Counter` again. Written
as `Column(Counter())`, it is a plain function call: the button and its `count` belong to
`Screen`, and each click runs the whole `Screen` again.

A state can be passed to a section inside. A change then redraws the sections that read it, and
not the one that made it, unless that one reads it too.

A section with arguments gets its own copy of each. `Section(Fill, list)` does not compile when
`Fill` takes a `std::vector<int>&`: the change would go to the copy and be lost. Pass a `State` to
change something of the caller.

To *redraw* is to run the function again. The sections inside run again too, also when nothing
changed for them. So keep slow work out of a section: use `keepResultOf(load)` or a section thread.

## What a section keeps

A section runs again on each change. Four functions keep something from one
run to the next, and each name says what happens to it:

```cpp what-a-section-keeps
const auto page = watch(Page::map);              // a change redraws
const auto view = watchAcrossThreads(View{});    // the same, and any thread may write it
const auto items = keepResultOf(loadItems);      // called once, only read
const auto chart = keepResultOf(loadChart, file, 2);   // called again when file changes
auto& engine = keep<Engine>(items.value());      // changes freely, never redraws
```

- **`keep<T>(args...)`** makes one `T` from `args` and returns a reference to it. `T` may
  be a type that cannot be copied or moved. Write `auto&`: without the `&`, a type
  that can be copied is copied, and changes to the copy are lost.
- **`keepResultOf(load)`** takes the function itself. `keepResultOf(load())` does not
  compile, because it would do the work again on every run. Its arguments follow it, up to
  four, and it is called again when one changes. `file` is a `State<std::string>` for a
  `const std::string&`, so its value counts. An argument needs `==`. What a lambda captures
  does not call it again.
- **`watch(value)`** computes `value` on every run and uses it only the first time, so
  keep it cheap.
- **Lifetime:** they are destroyed when the section leaves the screen, or when the window
  closes, before `App::run()` returns. Sections inside go before the section around them,
  and within one section the last one made goes first. So a kept thread may use an object
  kept above it, and an inner section may use what an outer one keeps.
- **In an `if`:** what a call keeps is destroyed when the section runs without reaching the
  call, and made anew the next time. To keep a value while it is hidden, call `watch` above
  the `if`.
- **In a function that a section calls:** `watch`, `keep` and `keepResultOf` work only in a function
  that returns an `Element`. In a helper that returns an `int` they do not compile, nor for a global.
- **Twice in one run** is an error, as nothing tells the two calls apart when one is left out.
  Give each its own section: `Column(Section(Gauge, speed), Section(Gauge, depth))`, not
  `Column(Gauge(speed), Gauge(depth))`. The same goes for a loop: use `ForEach` with
  a key.
- A call in a button's action is an error.

## Animation

`animateTo(target, duration)` returns a value that moves to `target` each time it
changes, instead of jumping there. The section says where things should be, and not how
they get there:

```cpp animation
static Element StorageBar(int percent) {
    const Theme& theme = currentTheme();
    const auto width = animateTo(static_cast<float>(percent) / 100.f, 300ms);
    const auto color = animateTo(percent > 90 ? theme.danger : theme.primary, 300ms);
    return Box(Modifier{}.fillMaxWidth().height(10).cornerRadius(5).background(theme.trackOff),
               Box(Modifier{}.fillMaxWidth(width.value()).height(10).cornerRadius(5)
                       .background(color.value())));
}
```

- **What moves:** a number, a `Color`, or an app's own quantity with `+`, `-` and `*` by a
  `double`. A `bool` does not compile: `animateTo(on ? 1.f : 0.f, 150ms)`.
- **Duration:** a `std::chrono` one, such as `150ms` (`using namespace std::chrono_literals`).
- **Easing:** the third argument. `Easing::SlowDown` is the default; the others are `Steady`,
  `SpeedUp` and `SpeedUpThenSlowDown`.
- **A new target on the way** starts from where the value is, so nothing jumps.
- **Cost:** while it moves, the sections that read `value()` run again on every frame. To
  keep a large section out of it, pass the result on to a small one that reads it. Once
  the value has arrived, nothing runs.
- **Tests:** time comes from the frames, so `scene.advance(75)` is halfway through 150 ms.

Call it on every run of the section, like `watch`. For a motion that repeats, or one with
several steps, write a `startSectionCoroutine` with `withFrameMillis()`.

## Theming

The window has a theme: the colors and fonts of everything that has none of its own. A theme
is a value that a function returns, so an app can have as many as it likes:

```cpp theme
Theme NightRed() {
    Theme theme = Theme::Dark(); // what is not set below stays as it is there
    theme.background = Color::fromHex(0xFF120808);
    theme.text = Color::fromHex(0xFFF0887C);
    return theme;
}

Element Settings() {
    return Row({.spacing = 12},
               Text("Theme"),
               Dropdown(windowTheme(),
                        Option(Theme::System(), "As the system"),
                        Option(Theme::Light(), "Light"),
                        Option(Theme::Dark(), "Dark"),
                        Option(NightRed(), "Night, red")));
}

int main() {
    return App({.title = "Demo", .theme = NightRed()}, MainScreen).run(); // it starts with this one
}
```

- **`windowTheme()`** is a `State`: show it, or write it as in `theme = Theme::Dark()`. Take it at
  the top of a section, like `watch`.
- **`currentTheme()`** has the colors that show now, for what a section draws itself:
  `Text("Late", {.color = currentTheme().danger})`. The section runs again when they change.
- **The window behind the content** has the `background` of the theme, and the title bar on
  Windows is dark or light with it.
- **`Theme::System()`** is what an app starts with: `Theme::Light()` or `Theme::Dark()`, as the
  system is set. It changes with the system while the app runs. On Linux it is always light for
  now. It takes themes of the app too:

```cpp theme-system
App app({.title = "Demo", .theme = Theme::System(Theme::Light(), NightRed())}, MainScreen);
```

- **Colors of your own** always win over the theme, so a fixed dark text can't be read in a dark
  window. Take colors from `currentTheme()`, or give the window a fixed theme:
  `.theme = Theme::Light()`.
- **A picture:** `renderToBitmap(elementRoot(MainScreen), 1280, 800, 1.f, NightRed())`.

A theme has four fonts, `titleFont`, `bodyFont`, `labelFont` and `captionFont`, and its text
colors apart from them: `Text("Live data", {.font = currentTheme().titleFont})`.

## Error handling

User code that throws — inside a `startSectionCoroutine` body, a section body, or
a `clickable(...)` or `pointerInput(...)` handler — is caught by the engine instead
of crashing the app. The error is reported through `AppOptions::onError` (or
`Composer::setErrorHandler(...)`); the default handler prints to stderr. A
throwing section leaves the last committed tree on screen and is retried on
the next frame; a throwing coroutine is cancelled and never resumed; a throwing
click handler only skips that click.

## Testing without a window

`miune/testing/recording_canvas.hpp` runs a UI headlessly. A `Scene` composes,
lays out and draws it on a `RecordingCanvas`, which keeps the drawing calls:

```cpp scene-section
#include <miune/testing/recording_canvas.hpp>

static Element Counter() {
    auto count = watch(0);
    return Column(Text(std::to_string(count)),
                  Button("+1", Modifier{}.key("add").clickable([count] { count = count + 1; })));
}
```

```cpp scene
miune::test::Scene scene(elementRoot(Counter), 400, 300);
scene.clickText("+1");                        // or scene.click(x, y)
scene.frame();                                // as a window does after input
assert(scene.canvas.findText("1"));
assert(scene.node("add")->bounds.h > 0);
assert(scene.errors.empty());
```

- **Drawing:** `scene.canvas.calls` has the clips, rects, texts, lines, meshes
  and images of the last drawn frame, with their colors. `of(kind)` and
  `texts()` pick from them.
- **Layout:** `scene.nodes()` lists every node with its bounds, and
  `scene.nodes(NodeKind::Button)` or `scene.node(key)` find some of them.
- **Input:** `scene.composer` takes keys, text, the wheel and mouse events.
- **Old pictures:** a window draws again only what changed. When that leaves out something that
  looks different, `scene.errors` says what and where, so `assert(scene.errors.empty())` finds it.
- **Out of reach:** `scene.outOfReach()` lists the elements that are cut off by the edge of the
  window with nothing that scrolls to them. Ask at each window size the app should work in, as
  [`tests/examples/click_through.hpp`](tests/examples/click_through.hpp) does for the examples.
- **Time:** `scene.advance(ms)` runs a frame later, for coroutines that `delay()`.
- **Text size** is 7 DIPs per character and 14 high (`canvas.charWidth`,
  `canvas.lineHeight`), so a layout is the same on every machine, but not
  exactly as in a window.

### Pictures without a window

`miune/backend/offscreen.hpp` (in `Miune::app`) draws a UI
into a picture in memory, with the same drawing and fonts as a window (Direct2D
and DirectWrite on Windows, Vulkan on Linux), but with no window on screen. For screenshots in scripts and docs,
and for tests that look at the pixels:

```cpp offscreen-picture
#include <miune/backend/offscreen.hpp>

Bitmap shot = miune::renderToBitmap(elementRoot(MainScreen), 1280, 800);
miune::savePng(shot, "screen.png");

// Step by step, with input, like a Scene:
miune::OffscreenView view(elementRoot(MainScreen), 1280, 800, 2.f);   // 2 pixels a DIP
view.click(40, 20);      // opens a dropdown, say: popups are in the picture
view.frame();
miune::savePng(view.picture(), "open.png");
```

`savePng` and `encodePng` (`<miune/core/png.hpp>`) write any `Bitmap` as a PNG
file, on any platform. `initOffscreen(width, height, scale)` and `pixels()` of
`D2DCanvas` and `VulkanCanvas` are the canvas underneath, for a host of your own.

## Text input

`TextField(State<std::string> value, Modifier{}.fillMaxWidth())` is a
single-line, UTF-8-aware editable field controlled by a `State` (the single
source of truth — typing writes it, external writes are reflected):

```cpp text-field
static Element NameCard() {
    auto name = watch(std::string(""));
    return Column(
        Modifier{}.fillMaxWidth().background(currentTheme().surface)
                  .cornerRadius(12).border(currentTheme().border).padding(16),
        TextField(name, Modifier{}.fillMaxWidth()),
        Text("Hello, " + std::string(name))   // live — recomposes as you type
    );
}
```

- **Focus** — clicking the field focuses it and places the caret at the click
  point; clicking anywhere else drops focus; `Escape` clears focus (the
  window's own Escape-to-close only fires when nothing is focused).
- **Editing** — typing inserts at the caret; `Backspace`/`Delete`,
  `Left`/`Right` (by codepoint), `Home`/`End`. Caret and focus survive
  recomposition (the node is reused by identity), and the section that built
  the field is subscribed to its value, so edits recompose exactly that
  section.
- **Selection** — drag to select a range (the highlight is drawn and edits
  act on the whole selection), `Shift`+arrows extend it, `Ctrl+A` selects
  all, and a plain click collapses it.
- **Clipboard** — `Ctrl+C`, `Ctrl+X` and `Ctrl+V` copy, cut and paste, also in a `TextArea` and a
  `NumberField`, and so do the older `Ctrl+Insert`, `Shift+Delete` and `Shift+Insert`. A line end
  pasted into a single-line field becomes a space.
- **Rendering** — the field is clipped to its bounds with an auto-scrolling
  caret, so long text never overflows (a trailing space counts toward the
  caret position). The classic API form `TextField(s, value, m)` works
  identically.

### TextArea (multi-line)

`TextArea(State<std::string> value, Modifier{}.fillMaxWidth().height(90))`
adds multi-line editing on the same model: text word-wraps to the content
width, **Enter** inserts a newline, **Up/Down** move between lines (keeping
the horizontal caret position), **Home/End** are line-aware, selection works
across lines, and a height-constrained area scrolls vertically to keep the
caret visible. The same `State` control and subscription rules apply.

- Not yet (text): undo, multi-line IME composition,
  horizontal scroll for very long unbroken lines.

### Copy a text of the app

```cpp copy
Element Coordinates(const std::string& position) {
    return Row({.spacing = 8},
               Text(position),
               Button("Copy", [position] { copyToClipboard(position); }));
}
```

`clipboardText()` gives the text back, or an empty one when something else is copied. Both work on
the UI thread, such as in the action of a button. In a test without a window they use a clipboard
in memory, so the test leaves alone what the user copied.

## Keyboard navigation

`Tab` / `Shift+Tab` moves the focus through every text field, every widget with a
value and everything with a `clickable` modifier, in draw order, and around at the
end. The whole UI works without a mouse, and an app does nothing for it:

| Focus on | Keys |
| --- | --- |
| anything clickable: a button, switch, checkbox, card | `Enter` or `Space` clicks it, once while held |
| `Slider` | the arrows step, `Home` / `End` go to the ends |
| `SegmentedButtons`, `RadioGroup`, `TabRow` | the arrows, `Home` / `End` select |
| `Dropdown` | the same; `Enter` or `Space` opens the list, `Escape` closes it |
| `Table` | `Up` / `Down`, `PageUp` / `PageDown`, `Home` / `End` select another row |
| the divider of a `SplitRow` or `SplitColumn` | the arrows move it, `Home` / `End` go to its limits |
| an item of a `LazyColumn` | `Up` / `Down`, `PageUp` / `PageDown`, `Home` / `End` go to another item |

- **The focus ring** goes around what has the focus, in the theme's `primary` color.
  It shows when the keyboard is used: a click focuses a button too, but leaves no
  ring on it. A text field always shows its focus.
- **Scrolling:** a `ScrollColumn`, `ScrollRow` or `LazyColumn` scrolls to what `Tab`
  focuses.
- **Lists:** a `LazyColumn` is one `Tab` stop. `Tab` goes through the parts of one item
  and then past the list; coming back, it returns to the item it left.
- **Text:** a text field focused with `Tab` has the caret at the end.
- `Escape` drops the focus.

## Keyboard shortcuts

`Modifier::shortcut(key, fn)` calls `fn` when a key is pressed. Put it on the
root of a screen and it works in the whole window:

```cpp shortcuts
static Element Player(State<bool> playing, State<double> speed) {
    return Column(Modifier{}
                      .fillMaxWidth().fillMaxHeight()
                      .shortcut(Key::Space, [playing] { playing = !playing; })
                      .shortcut(Char{'+'}, [speed] { speed = speed * 2; })
                      .shortcut(Char{'-'}, [speed] { speed = speed / 2; })
                      .shortcut(Key::S, Mods::Ctrl, [] { /* save */ })
                      .shortcut(Key::F5, [] { /* reload */ }),
                  Text(playing ? "Playing" : "Paused"));
}
```

- **Keys:** with a `Key` (`Key::F5`, `Key::Space`, `Key::S`, `Key::D1`) Shift,
  Ctrl and Alt must be exactly the given `Mods` (`Mods::Ctrl | Mods::Shift`).
  Keys without a name are `static_cast<Key>(vk)` with the Win32 key code.
- **Characters:** with a `Char` (`Char{'+'}`) the key must type that character
  with the current keyboard layout. So `Char{'+'}` is Shift+= on a US keyboard
  and also the `+` on the keypad. Letters match either case, and Shift must be
  as given. Other characters ignore Shift.
- **Strong types:** `Key`, `Mods` and `Char` are distinct types. A plain
  number or `'s'` is not a key, so `shortcut('s', fn)` does not compile.
- **Held keys** do not repeat a shortcut.
- **`Modifier::onKey(f)`** is the general form. `f` gets a `KeyEvent` with
  `key`, `mods`, `ch` (the character the key types without Ctrl and Alt) and
  `repeat`, and returns `true` when it used the key. `e.mods.has(Mods::Shift)`
  or `e.shift()` tells if Shift is held.
- **Who gets a key:** an open dropdown list first (`Escape` closes it), then
  the focused widget (a text field takes its editing keys, the arrows move a
  slider), and `Enter` and `Space` click a focused button. Then the handlers:
  first those of the focused element and the elements around it, innermost
  first, then all others, the last in the tree first. A key nobody used moves
  the focus (`Tab`, and the arrows in a list) or drops it (`Escape`). `Escape` with nothing focused closes
  the window.
- **Typing wins:** while a text field is focused, a key that types a character
  goes to the field, not to a shortcut. `Ctrl+S` and `F5` still work.
- The character of a used key is not typed anywhere.

## Scrolling

`ScrollColumn(Modifier{}.fillMaxWidth().height(200), children...)` lays its
children out with unbounded height, clips them to the viewport, and scrolls
them with the **mouse wheel**. When the content overflows, a scrollbar
appears beside it, and the children get 12 less of the width. Give it a bounded height (`.height(200)` or `.fillMaxHeight()`);
without one it sizes to its content and has nothing to scroll. Children are
placed at on-screen positions, so clicks and focus follow what is visible.
A list in it that has no more to show leaves the wheel to the page around it.

**`LazyColumn`** is the lazy, recycled version for fixed-height item lists:

```cpp lazy-column
LazyColumn(
    1000, 32,                                 // itemCount, itemHeight
    Modifier{}.fillMaxWidth().height(220),   // the viewport
    [selected](int i) -> Element {            // the item factory
        return Box(
            Modifier{}.fillMaxWidth().height(32)
                      .clickable([selected, i] { selected = i; }),
            Text("Item " + std::to_string(i + 1)));
    })
```

Only the visible window of items (plus a small buffer) is composed — a
1000-item list holds ~8 nodes in the tree — and as the list scrolls, items
that stay visible **recycle their nodes** (stable per-item keys matched by
the engine's keyed reconciliation), so interaction state survives scrolling.
The factory must produce items that fit `itemHeight`. The demo's item list
is a 1000-item `LazyColumn`.

`ScrollRow` is the horizontal mirror — children are laid out with unbounded
width, clipped to the viewport, and scrolled with the **horizontal wheel**
(`WM_MOUSEHWHEEL`) or **Shift+wheel**. Its scrollbar takes 12 of the height. The demo's Volume card has a
horizontally scrollable strip of color swatches.

`Slider` sets a number by dragging a thumb along a track. Its options have the names of
a `NumberField`'s:

```cpp slider
Slider(volume, Modifier{}.fillMaxWidth()),            // 0 to 1
Slider(speed, {.min = 0.5, .max = 4, .step = 0.5}),   // stops at 0.5, 1, ... 4
Slider(speed, {.max = 4, .enabled = hasData}),        // dimmed while there is no data
Slider(engine.power(), [](double power) { send(SetPower{power}); }, {.max = 100})
```

The value is a `State<float>` or a `State<double>`, or one kept elsewhere with what to do
on a change. A click on the track jumps there, the arrows go to the next stop (without a
`step`, by a twentieth of the range), `Home` and `End` to the ends. The section that built it
is subscribed to the value, so a label beside it follows a drag. The demo's Volume card shows
one.

## Switching a setting

`Switch(darkMode)` shows a `State<bool>` and flips it on a click, or on Space while it has
focus. A value kept elsewhere comes with what to do on a change:

```cpp switch
Switch(darkMode),
Switch(smoothing, {.enabled = hasData}),   // dimmed while there is no data
Switch(engine.running(), [](bool on) { send(RunEngine{on}); })
```

`Switch(engine.running())` alone does not compile, as nothing would flip it. A switch takes effect
at once; to pick what to include, use a `Checkbox`, which has a label.

## Choosing an option

Three widgets pick one of several options. Each `Option` names the value it
stands for and its label, so the selection is a value of your own type, kept in
a `State` that the widget reads and writes:

```cpp options
enum class Speed { real, ten, hundred };
enum class Weather { calm, windy, stormy };

static Element Simulation() {
    auto speed = watch(Speed::real);
    auto weather = watch(Weather::calm);
    return Column(
        SegmentedButtons(speed,
                         Option(Speed::real, "1x"),
                         Option(Speed::ten, "10x"),
                         Option(Speed::hundred, "100x")),
        RadioGroup(weather,
                   Option(Weather::calm, "Calm"),
                   Option(Weather::windy, "Windy"),
                   Option(Weather::stormy, "Stormy")));
}
```

To pick from a list, say how each item reads, and what its value is when that
is not the item itself, such as an id. The names are not written twice:

```cpp options-from-a-list
auto shipId = watch(ships.front().id);
Dropdown(shipId, ships, &Ship::id, &Ship::name, Modifier{}.width(200));

auto unit = watch(std::string("kn"));
SegmentedButtons(unit, units, [](const std::string& u) { return u; });
```

A `Modifier` goes after the State for options (`SegmentedButtons(speed,
Modifier{}.width(300), Option(...), ...)`) and last for a list.

When the value lives elsewhere, pass it and a function to call instead. The
widget keeps no copy of its own, so it shows a choice only once you pass the
new value:

```cpp options-with-a-function
SegmentedButtons(sim.status().speed, [](Speed s) { sim.send(SetSpeed{s}); },
                 Option(Speed::real, "1x"), Option(Speed::ten, "10x"));
```

The value must come from something that recomposes the UI when it changes, such
as a `State` or a `CrossThreadState`. A value that is not among the options selects
none. The widgets also take an index and a list of labels
(`Dropdown(index, {"Tug", "Ferry"})`), where any number that is not an index,
such as `-1`, selects none.

- **Which one:** `SegmentedButtons` for a few short options, `RadioGroup` for a few
  longer ones, `Dropdown` for many options or little room.
- **The list of a dropdown** opens on top of everything else, below the box or
  above it where there is more room, and scrolls when it is long. A press beside
  it or `Escape` closes it.
- **Keyboard:** each widget is one `Tab` stop. The arrows, `Home` and `End` select;
  `Enter` or `Space` opens a dropdown and takes the marked option.

### Tabs

`Tabs` switches between views. Each `Tab` names the value it stands for, its
title and the view it shows, so the code reads like the screen:

```cpp tabs
enum class Page { map, dynamics };
auto page = watch(Page::map);

return Tabs(page,
            Tab(Page::map, "Map", MapView),
            Tab(Page::dynamics, "Dynamics", DynamicsView));
```

- **The value** can be an `enum class`, a number, a string, anything comparable.
  Pass a `State` that the tabs write, or the value and a function told about a
  choice when the app keeps it: `Tabs(page, [](Page p) { ... }, Tab(...), ...)`.
- **Views:** any function returning an `Element`. Only the selected one is built,
  each in its own place, so each keeps its own state. A view with parameters gets them after
  it, copied as in `Section`:
  ```cpp tab-with-arguments
  Tab(Page::map, "Map", ShipMap, ships, selected)
  ```
- **Layout:** the titles fill the width, each tab as wide as its title, with a bar
  under the selected one; the view goes below. `Tabs` fills the room it is given;
  `Tabs(page, Modifier{}..., Tab...)` sizes it otherwise. A view that should take
  all the height left gives itself `weight(1)`.
- **Titles apart from the views**, such as in a toolbar: `TabRow` takes the same
  arguments, with tabs that have no view: `TabRow(page, Tab(Page::map, "Map"), ...)`.

It is one `Tab` stop; `Left`, `Right`, `Home` and `End` switch tabs.

## Images

`Image(bitmap, scale, Modifier)` shows a picture. `loadPng(path)` reads a PNG
file, and gives a `Bitmap` unless the file is missing or broken:

```cpp image
static const Bitmap logo = loadPng("assets/logo.png").value_or(Bitmap{});   // load once

static Element Header() {
    return Row(Image(logo, Modifier{}.size(48, 48)),
               Text("Miune"));
}
```

- **Size:** one image pixel is one DIP. An image too big for its place shrinks
  and keeps its shape. `Modifier` sizes it like any other element.
- **`ContentScale`:** how the picture fills its element. `Fit` (the default)
  shows all of it, `Crop` fills the element and cuts the sides off,
  `FillBounds` stretches it, and `None` keeps its size, centered and cut to the
  element.
- **PNG files:** every PNG kind is read: gray, color, palette, with or without
  alpha, 1 to 16 bits, interlaced. `loadPng` returns a `std::optional<Bitmap>`, empty when the file cannot
  be read; pass a `std::string*` to learn why: `loadPng(path, &error)`. `decodePng(bytes)` reads
  a PNG that is already in memory.
- **Your own pixels:** `Bitmap(w, h, rgba)` takes 8-bit RGBA rows, top to
  bottom. Copies of a `Bitmap` share their pixels, so they are cheap to pass
  around.
- **Large images:** the Vulkan canvas gives an image bigger than its atlas its
  own texture, and frees it when no `Bitmap` uses it anymore.

## Custom drawing

`DrawArea(Modifier, onDraw)` is an element the app draws itself: a chart, a
plot, a custom control.

```cpp draw-area
static Element LevelMeter(State<float> level) {
    return DrawArea(
        Modifier{}.fillMaxWidth().height(120),
        [level](DrawScope& d) {
            const int h = static_cast<int>(level * d.height());
            d.fillRect({0, d.height() - h, d.width(), h}, currentTheme().primary);
        });
}
```

- **Coordinates** are local: `(0, 0)` is the top-left corner of the element
  (inside its padding) and `d.width()` x `d.height()` its size in DIPs.
  Drawing is clipped to the element.
- **Primitives** are those of `Canvas`: `fillRect`, `fillRoundedRect`,
  `strokeRoundedRect`, `drawText`, `drawImage`, `drawPolyline`, `drawPoints`,
  `strokePolygon`, `strokeCircle`, `strokeArc`, `fillPolygon`, `drawMesh`, plus
  `measureText` and `pushClip` / `popClip`. Positions and sizes may be
  fractions; `{x * w, 0, 1, d.height()}` takes ints and floats mixed.
- **State** read in `onDraw` counts as read by the section that built the
  element, so a write repaints it. `currentTheme()` works too. Capture by
  value, and do not write state or call `watch` or `keep` in `onDraw`.
- **Size:** a `DrawArea` has none of its own; set it with `size`, `height`,
  `fillMaxWidth`, `weight` and so on.
- A throwing `onDraw` is reported through `onError` and skipped.

Demo: `miune_drawing_demo` (`examples/drawing`).

### Transforms

`d.pushTransform(m)` draws everything up to the matching `popTransform()`
through an `Affine2D`: moved, scaled, rotated or all of them. Keep one in a
`State` as the view, and content coordinates stay the same while the user pans
and zooms:

```cpp transform
static Element PanAndZoom() {
    auto view = watch(Affine2D{});
    return DrawArea(
        Modifier{}.fillMaxWidth().height(300).pointerInput([view](const PointerEvent& e) {
            if (e.type == PointerEventType::Drag)
                view = Affine2D::translate(e.dx, e.dy) * view;
            if (e.type == PointerEventType::Wheel)   // the point under the mouse stays
                view = Affine2D::scale(std::pow(1.1f, e.wheel), {e.x, e.y}) * view;
        }),
        [view](DrawScope& d) {
            d.pushTransform(view);
            d.fillRect({40, 40, 100, 60}, currentTheme().primary);
            d.popTransform();
        });
}
```

- **Order:** `p * q` applies `q` first, then `p`. Nested pushes combine the
  same way, so an arrow at `at` is drawn around its own `(0, 0)` with
  `translate(at.x, at.y) * rotate(degrees)`.
- **Back to the content:** `view.inverse().apply({e.x, e.y})` is the content
  under the mouse, `view.inverse().bounds({0, 0, d.width(), d.height()})` the
  part of it in view.
- **Widths** of lines, corner radii and text scale too. For a line that stays
  1 DIP wide, draw it `1 / view.scaleFactor()` wide.
- **Clips** stay upright: a rotated clip is the bounding box of its rect.

### Lines, circles and arcs

`drawPolyline` draws an open line, `strokePolygon` a closed one, `strokeCircle`
and `strokeArc` the round ones. A `StrokeStyle` says how; name only what differs
from a solid line 1 DIP wide:

```cpp strokes
static Element Route(std::vector<Point> planned, std::vector<Point> actual) {
    return DrawArea(
        Modifier{}.fillMaxWidth().height(300),
        [planned, actual](DrawScope& d) {
            const Theme& t = currentTheme();
            d.drawPolyline(planned, t.textSecondary, {.width = 2, .dash = {8, 4}});
            d.drawPolyline(actual, t.primary, {.width = 3, .join = StrokeJoin::Round});
            for (const Point& p : planned) d.strokeCircle(p, 10, t.border);
        });
}
```

- **Dashes:** `dash` lists dashes and gaps in turn. `{0, 6}` with
  `StrokeCap::Round` is a dotted line. `dashOffset` moves the pattern along the
  line, so animating it makes the dashes march.
- **Corners** are `StrokeJoin::Miter` (pointed), `Round` or `Bevel`. A miter
  longer than 4 line widths is cut off like a bevel.
- **Ends** of the line and of every dash are `StrokeCap::Butt`, `Round` or
  `Square`.
- **Arcs:** `strokeArc(center, radius, start, sweep, color, style)` takes
  degrees from 3 o'clock, clockwise when positive. An arc from the top down the
  right side is `-90, 180`.
- **Translucent** lines have one even color, also where they cross themselves.
- **Long lines** may reach far out of the element. Only the part in view is
  drawn, and points closer than a tenth of a pixel are left out.

### Polygons and meshes

`d.fillPolygon(points, color)` fills a ring of points, which may bend inwards.
It suits small shapes that change, such as an arrow or a marker. For a large
shape that stays the same, such as a map, build a `Mesh` once and draw it in
every frame: the GPU keeps its copy.

```cpp mesh
static Element Map(State<Affine2D> view) {
    const auto land = keepResultOf([] { return Mesh::polygons({coast(), lake(), island()}); });
    return DrawArea(
        Modifier{}.fillMaxWidth().weight(1),
        [view, land](DrawScope& d) {
            d.pushTransform(view);
            d.drawMesh(land.value(), currentTheme().success);
            d.popTransform();
        });
}
```

- **Rings:** `Mesh::polygon(ring)` fills one ring, `Mesh::polygons(rings)`
  several, in any order and direction. A ring inside another one is a hole in
  it, and a ring inside that hole is filled again. Rings should not cross
  themselves or each other.
- **Triangles** of your own: `Mesh(vertices, indices)`, three indices each.
  They should not overlap, or a translucent color may show twice there.
- **Cost:** building a mesh of 10,000 points takes a few milliseconds, one of
  100,000 points about 50, and up to a second with hundreds of holes. A `Mesh`
  can be built on another thread. Copies of it share the same triangles, and
  the GPU copy goes away with the last one.
- **Very large meshes** (over about 100,000 points) draw fastest on Vulkan.
  Direct2D prepares one in its first frame, which can take a few hundred
  milliseconds, and may then not reach 60 frames per second when zoomed in.

## Line plots

`LinePlot(series, options, Modifier)` draws values over time, or over any other
x, with labeled axes, a grid and a legend:

```cpp line-plot
static Element Rudder(CrossThreadState<PlotSeries> angle, CrossThreadState<PlotSeries> order) {
    return LinePlot({angle.copy(), order.copy()},
                    {.window = 60, .minY = -35, .maxY = 35,
                     .xTitle = "Time (s)", .yTitle = "Angle (°)"},
                    Modifier{}.fillMaxWidth().height(160));
}
```

```cpp line-plot-data
// in main():
const CrossThreadState<PlotSeries> angle(PlotSeries{.label = "Rudder"});
// on any thread, for every new value:
angle.update([&](PlotSeries& s) {
    s.points.push_back({seconds, degrees});
    s.keepLast(60);
});
```

- **Series:** a `PlotSeries` has a `label` for the legend (none when empty), its
  `points` by ascending x, and optionally a `color` and a `width`. The theme
  gives the first six series their colors; give any further ones your own.
- **Rolling window:** `window = 60` shows the newest 60 units of x. The plot
  fills up from the left, then rolls. `keepLast(60)` drops what has rolled out of
  view, so the series does not grow forever. Without a window, all points are shown.
- **The y axis** follows the visible values in whole steps. `minY` and `maxY` fix
  one end or both; lines are cut off there.
- **Showing and hiding series:** a series with `visible = false` keeps its legend
  entry, dimmed, but its line is not drawn and it does not count for the y axis.
  Give it a `State<bool>`, and a click on the legend entry switches the series:

  ```cpp plot-toggle
  auto showRudder = watch(true);
  return LinePlot({{.label = "Rudder", .points = rudder, .visible = showRudder},
                   {.label = "Heading", .points = heading}});
  ```

  The same state can drive a `Checkbox(showRudder, "Rudder")` elsewhere. A value kept in the
  app comes with what to do on a change: `.visible = {run.shown, onChange}`.
- **Axis titles:** `xTitle` and `yTitle` say what the axes show, with the unit.
  The x title is centered under the x labels, the y title stands above the y
  labels; the plot gives up the room they take.
- **Markers:** `markers` draws lines and points over the series, each with an
  optional short label and its own color. What is given says what is drawn:
  `{.x = 12, .label = "1"}` is a vertical line, such as an event or the time a
  playback has reached; `{.y = -30, .label = "Limit"}` a horizontal line;
  `{.x = 45, .y = 35, .label = "Peak"}` a point. `axis = PlotAxis::Right`
  reads y against the right axis. Nothing shows outside the ranges on screen.
  A point can have a shape, to tell kinds of points apart:
  `.shape = MarkerShape::Cross` (or `Square`, `Diamond`, `Triangle`; `Circle`
  by default).
  A marker that is not always there has `.visible`, as a series does:
  `{.y = 30, .label = "Limit", .visible = showLimit}`.
  With many vertical markers, `markerLabels = PlotMarkerLabels::Above` puts
  their labels in a strip above the plot, clear of the lines.
- **Comparing runs:** `group` on a series puts the group's name once in the
  legend, before its series ("Trial: Rudder Heading  Model: Rudder Heading").
  A band fills between two series, given as they are, in a light tint of the
  second one's color:
  ```cpp plot-band
  PlotSeries model{.label = "Heading", .group = "Model"};
  PlotSeries trial{.label = "Heading", .group = "Trial"};
  LinePlot({trial, model}, {.bands = {{.from = model, .to = trial, .label = "Difference"}}}, m);
  ```
  `above` and `below` give each side its own tint and legend entry, switching
  where the lines cross: `.above = {.color = theme.danger, .label = "Model above"}`.
- **Dashed lines:** `dash` on a series draws it dashed, with the lengths of
  dashes and gaps in pixels, as in `StrokeStyle`: `ordered.dash = {8, 5};`. The
  legend mark shows the same pattern, fitted to two dashes.
- **Gaps:** a point with a NaN interrupts the line. Add one where a sensor drops
  out, or where a heading goes from 359 to 0 degrees.
- **A second y axis:** a series with `axis = PlotAxis::Right` is read against a
  y axis on the right, with its own range (or `minY2` / `maxY2`) and title
  (`y2Title`), for values of another unit. The grid follows the left axis; the
  legend marks such a series with an "R" after its label.
- **Size:** like a `DrawArea` it has none of its own. Long series are fine: what
  is drawn depends on the width of the plot, not on the number of points.

Demo: `miune_live_demo` (`examples/live`).

## Tables

`Table` shows the app's own objects, one in each row. A column names its title
and the field it shows:

```cpp recording
struct Recording {
    int id;
    std::string name;
    double minutes;
    Quality quality;
};
```

```cpp table-objects
auto opened = watch(std::optional<int>{});

return Table(opened, recordings, keyedBy(&Recording::id),
             Modifier{}.fillMaxWidth().height(300),
             TableColumn("Name", &Recording::name),
             TableColumn("Length (min)", &Recording::minutes, {.decimals = 1}),
             TableColumn("Quality", &Recording::quality, qualityName));
```

- **Selection:** a click on a row, or the arrow keys, `Page Up`, `Page Down`, `Home` and
  `End`, write its id to `opened`. The table scrolls to a row that the app selects. Without
  the `State` and the key, `Table(recordings, TableColumn(...), ...)`, rows cannot be
  selected. An app that keeps the selection itself passes the value and a function, as with
  `Tabs`.
- **Order:** a click on a header sorts by the values of that column, a second one turns the
  order round, a third one goes back to the order of the app.
- **Columns:** in place of a field, any function of a row. Numbers line up at their end. A
  number with a fraction names its decimals. A value that is neither text nor a number
  takes a function for its text (`qualityName`), and still sorts as the value.
- **Narrow windows:** every column stays in sight. The widest give up their width first, and
  text that does not fit ends in "…". Numbers are cut last.
- **Many rows:** with a height, the rows scroll below the header, and only those in sight
  are drawn. The text of every row is made each time the section is built.
- **Mistakes do not compile:** a field of another struct, a number without its decimals, an
  `enum` without its text.

A cell stands out by a function that gives its `CellStyle`, from the value or from the whole
row. A `styledBy` before the columns gives the `RowStyle` of a whole row, and `evenRows` colors
every second one:

```cpp table-cell-style
CellStyle qualityStyle(Quality quality) {
    if (quality != Quality::Draft) {
        return {};   // as usual
    }
    return {.color = Colors::danger, .border = Colors::danger};
}

CellStyle lengthStyle(double minutes) {
    if (minutes < 60) {
        return {};
    }
    return {.background = Colors::primary.withAlpha(48), .area = CellArea::WholeCell};
}

RowStyle recordingStyle(const Recording& recording) {
    if (recording.minutes > 0) {
        return {};
    }
    return {.color = Colors::textSecondary, .background = Colors::danger.withAlpha(30)};
}
```

```cpp table-styles
return Table(recordings,
             {.evenRows = currentTheme().text.withAlpha(10)},
             styledBy(recordingStyle),
             TableColumn("Name", &Recording::name),
             TableColumn("Length (min)", &Recording::minutes, {.decimals = 1},
                         styledBy(lengthStyle)),
             TableColumn("Quality", &Recording::quality, qualityName, styledBy(qualityStyle)));
```

By default the background and the border of a cell go around its text, with rounded corners.
The style of a cell goes over that of its row, which goes over `evenRows`.

Demo: `miune_table_demo` (`examples/table`).

### Plain text

For a few fixed rows that are not objects, each column names its title and where
its text goes, and each row lists its cells:

```cpp table
Table({{"Zig-zag 10/10"}, {"Trial", TextAlign::End}, {"Model", TextAlign::End}},
      {{"First overshoot", "8.8°", "8.8°"},
       {"Second overshoot", "8.1°", "17.8°"}},
      Modifier{}.fillMaxWidth())
```

Each column is as wide as its widest cell; the first takes the room left when
the table is wider (or gives it up when narrower, cutting its text off). The
header is in the label font, and thin lines separate the rows.

## Pointer input

`Modifier::pointerInput(f)` gives an element the mouse itself: positions, all
buttons, drags and the wheel. It works on any element; on a `DrawArea` the
positions are in the coordinates `onDraw` draws in.

```cpp pointer-input
static Element Marker(State<Point> at, State<float> radius) {
    return DrawArea(
        Modifier{}.fillMaxWidth().height(300).pointerInput(
            [at, radius](const PointerEvent& e) {
                if (e.type == PointerEventType::Drag) at = Point{e.x, e.y};
                if (e.type == PointerEventType::Wheel) radius = radius * std::pow(1.1f, e.wheel);
            }),
        [at, radius](DrawScope& d) { d.drawPoints({at}, currentTheme().primary, radius); });
}
```

- **Events:** `Press`, `Release`, `Click`, `Drag` (moved with a button held), `Move`
  (moved without one), `Leave`, `Wheel`, and `Cancel` when the window loses the
  mouse during a press. Each has the position `x`, `y`, the element's `size`
  and the held modifier keys `mods` (`e.mods.has(Mods::Ctrl)`).
- **Click or drag:** a press ends in either a `Click` or `Drag`s, never both, so
  one button can select and pan. It becomes a drag after moving 4 DIPs.
  `clicks` is 2 for a double click (which comes after a `Click` with 1).
- **Capture:** after a `Press` the element gets all events until every button
  is released, also outside of its bounds.
- **What is on top wins:** a button over the element keeps its own clicks.
- **Declining:** a handler that returns `false` from a `Press` or `Wheel` passes
  it on to what is beneath, or to the enclosing scroll container. A handler
  that returns nothing takes every event.
- Handlers repaint by writing a `State`.

### Mouse pointer

`Modifier::cursor(Cursor)` sets the mouse pointer over an element. Change it
with a `State`, for example to show a closed hand during a drag:

```cpp cursor
auto holding = watch(false);
DrawArea(Modifier{}.fillMaxWidth().height(300)
             .cursor(holding ? Cursor::Grabbing : Cursor::Grab)
             .pointerInput([holding](const PointerEvent& e) {
                 if (e.type == PointerEventType::Press) holding = true;
                 if (e.type == PointerEventType::Release) holding = false;
             }),
         draw);
```

- **Shapes:** `Arrow`, `Hand`, `Grab`, `Grabbing`, `Crosshair`, `Text`, `Move`,
  `ResizeHorizontal`, `ResizeVertical`, `ResizeDiagonal`, `ResizeAntiDiagonal`,
  `Wait` and `NotAllowed`. Windows has no grab hands, so Miune draws those two.
- **Inside:** the elements in it show the same pointer unless they set their
  own. The topmost element under the mouse decides, so a button on top of a
  `Grab` area shows the arrow.
- **While pressed:** the pointer of the element the button was pressed on
  stays until the release, also outside of it.
- **Text fields** show the I-beam by themselves; buttons, checkboxes,
  scrollbars and the other controls show the arrow.
- A custom host shows `Composer::cursor()` after input and after `update()`.

### Tooltips

`Modifier::tooltip(text)` explains an element in plain words: once the pointer
has rested on it for half a second (`Composer::kTooltipDelayMs`), a small box
with the text shows near the pointer, above everything else, until the pointer
leaves or a button or key is pressed. Long text wraps at 320 DIPs, and a `\n`
starts a new line. The box takes the colors of the theme where the modifier is
made, inverted.

```cpp tooltip
Box(Modifier{}.tooltip("How fast the turn rate grows per degree of rudder"),
    Text("K'"))
```

## Threads that belong to a section

`startSectionThread(f)` starts a thread that runs `f` and shows its result in the section. The
app needs no lock, no join and no `CrossThreadState` for it:

```cpp section-thread
void Measure(WorkerThread<Reading>& worker) {
    Reading reading;
    while (worker.waitFor(1ms)) {   // false when the section leaves the screen
        addSample(reading);
        worker.publish(reading);
    }
}

static Element Live() {
    const auto reading = startSectionThread(Measure);
    return Column(Text("{:.1f} °C", reading.value().celsius),
                  Button("Save", [reading] { save(reading.value()); }));
}
```

It starts one thread when the section appears, not on each redraw. `prepareSectionThread(f)`
starts none until `startThread()`, which also passes on what `f` takes after the worker:

```cpp prepared-section-thread
void Export(WorkerThread<int>& worker, std::string file) {
    for (int part = 1; part <= 100 && worker.running(); ++part) {
        writePart(file, part);
        worker.publish(part);
    }
}

static Element ExportButton() {
    const auto exporting = prepareSectionThread(Export);
    return Column(Text("{} % done", exporting.value()),
                  Button("Export", [exporting] { exporting.startThread("route.csv"); },
                         {.enabled = !exporting.running()}));
}
```

A thread that shows nothing takes `WorkerThread<>&`. One that waits on a condition of its own
passes `stopToken()` to the wait, which then ends with the section and needs no time limit:

```cpp section-thread-without-a-value
class Recorder {
public:
    void add(Sample sample) {
        {
            const std::lock_guard lock(m_mutex);
            m_samples.push_back(sample);
        }
        m_added.notify_one();
    }

    void saveUntil(std::stop_token stop) {
        std::unique_lock lock(m_mutex);
        while (m_added.wait(lock, stop, [this] { return !m_samples.empty(); })) {
            const auto samples = std::exchange(m_samples, {});
            lock.unlock();
            save(samples);
            lock.lock();
        }
    }

private:
    std::mutex m_mutex;
    std::condition_variable_any m_added;   // the one that takes a stop token
    std::vector<Sample> m_samples;
};

static Element Recording() {
    auto& recorder = keep<Recorder>();
    startSectionThread([&recorder](WorkerThread<>& worker) {
        recorder.saveUntil(worker.stopToken());
    });
    return Button("Add", [&recorder] { recorder.add(Sample{}); });
}
```

**When the thread ends**

- When its function returns.
- When its section leaves the screen, such as in an `If` or a `LazyColumn` row that is scrolled
  away, or when the window closes. The function is asked to return, and the UI thread waits for it.
- Not when the window is covered or minimized, and not when the section is scrolled out of view
  in a `ScrollColumn`.

**What blocks**

- Nothing in the section does: `startSectionThread()`, `startThread()`, `requestStop()` and
  `value()` return at once.
- `worker.waitFor()` blocks only the thread that calls it, and returns early when it should end.
- A `std::stop_callback` on `worker.stopToken()` runs on the UI thread, so keep it short.
- The window stands still while it waits for a function to return at the end. A function that
  uses none of `waitFor()`, `running()` and `stopToken()` makes that long, and a wait of more than 100 ms goes to
  the error handler.

**Good to know**

- **`value()`** is the newest published value, without a copy, in a section and in a
  button's action. The UI thread takes over each new one between two frames. Before
  the first one it is `T{}`.
- **`publish(value)`** copies the value, or moves it with `std::move`. Of several in one
  frame only the newest is shown, so publish a large value less often.
- **What it may use:** the thread ends before anything that the section keeps above it is
  destroyed, so a lambda may capture that by reference. What both threads use needs a
  lock or a `CrossThreadState`.
- **Arguments** are copied for the thread. `std::string_view`, `const char*` and `T&` do not
  compile.
- **An exception** in the function goes to the error handler, and the thread has ended.
- `startThread()` while the thread runs does nothing. `requestStop()` asks it to end.
- Each one is a real thread of the system. For many small jobs, use one
  thread that does them in turn.

## Data from other threads

A `State` belongs to the UI thread. A `CrossThreadState` may be written and read on
any thread, and a write wakes the window:

```cpp cross-thread-state
static Element Speed(CrossThreadState<float> knots) {
    return Text("Speed: {:.1f}", knots.copy());
}

int main() {
    const CrossThreadState<float> knots(0.f);
    std::atomic<bool> stop{false};
    std::thread sensor([&] { while (!stop) knots = readSensor(); });
    const int code = App({.title = "Speed"}, elementRoot(Speed, knots)).run();
    stop = true;
    sensor.join();
    return code;
}
```

- **Only the newest value** is shown, once per frame. A thread may write as
  often as it likes without work piling up, and a value that nothing
  on the screen reads does not wake it.
- **One value per frame:** a section and its `onDraw` see the same one. Event
  handlers, coroutines and other threads get the newest.
- **Changing it in place:** `++total` and `total += 5` let no other write in between, as in a
  `std::atomic`. `total = total + 1` would, so it does not compile. `const int id = ++next;` gives
  each thread a number of its own.
- **A larger value:** a thread that is the only one to write it changes its own copy, and shows it with
  `signal = mine;`. When several threads change parts of one value, write
  `log.update([&](std::vector<Line>& lines) { lines.push_back(line); });`.
- **Inside a section**, `watchAcrossThreads(v)` makes one. For work that belongs to
  the screen, [a section thread](#threads-that-belong-to-a-section) needs no lock and no join.
- **Large values** are copied when read and written; share them with a
  `CrossThreadState<std::shared_ptr<const T>>`.

`app.post(fn)` runs a function on the UI thread instead, for a one-time event or
to write a `State`. Every function runs, in the order posted. The `App` has to
exist while a thread posts to it.

Demo: `miune_live_demo` (`examples/live`).

## Reading the command line

`miune::Arguments` (in `<miune/core/arguments.hpp>`, part of `miune.hpp`) reads
the command line into a plain struct. Each field is an option named after the
field, and its initial value is the default. It uses the standard library only,
so it also works in a program without a window.

```cpp arguments
enum class Fit { width, height, both };

struct Options {
    bool fullscreen = false;              // a flag: --fullscreen
    int zoom = 100;                       // --zoom N, 100 when not given
    Fit fit = Fit::both;                  // --fit width|height|both
    std::optional<std::string> file;      // --file TEXT, empty when not given
};

Options o;
miune::Arguments args(o, "viewer", "Shows a picture.");
args.describe(o.fullscreen, "start in full screen")
    .describe(o.file, "PATH", "the picture to open");   // PATH instead of TEXT

const auto parsed = args.parse(argc, argv);   // std::expected<Parsed, std::string>
if (!parsed) {                                // names the option, points to --help
    std::println(stderr, "{}", parsed.error());
    return 2;
}
if (*parsed == miune::Parsed::Help) {
    std::print("{}", args.help());
    return 0;
}
// o holds what was given.
```

- A field `listScenarios` or `list_scenarios` is the option `--list-scenarios`.
- A `bool` is a flag. An integer, a floating-point number, a `std::string`, an
  `enum class` (its enumerators, valued 0 to 63, are the words it takes), or a
  `std::optional` or `std::variant` of those is a value, given as
  `--name value` or `--name=value`. A `std::variant` takes the first
  alternative that fits: `std::variant<double, Pace>` with
  `enum class Pace { fastest }` takes `--speed 10` and `--speed fastest`.
  If a value is given twice, the last one counts.
- `describe(field, help)` or `describe(field, placeholder, help)` adds the help
  text of an option. The field is found by its address, so it must be a field
  of the struct passed in.
- `--help` is always there, unless the struct has a field called `help`. With
  `--help` anywhere, `parse` writes nothing and returns `Parsed::Help`.
- The errors: an unknown option, a value missing, a value given to a flag, a
  value that does not fit (`--zoom takes a whole number, got "big"`), or a word
  that is not an option. Each ends with `Run viewer --help to see the options.`
  Rules of the program's own, such as a number above 0, are checked after
  parsing.
- The struct must be an aggregate (public fields, no constructors, no base
  classes) with at most 32 fields. The field names are read at compile time
  from the name the compiler gives a template instantiated for each field, as
  Boost.PFR does; this works with MSVC, GCC and Clang.

`help()` writes the usage, the summary and one aligned line per option, with
the defaults:

```
Usage: viewer [options]

Shows a picture.

Options:
  --fullscreen             start in full screen
  --zoom N                 (default 100)
  --fit width|height|both  (default both)
  --file PATH              the picture to open
  --help                   print this help and stop
```

## Classic API (legacy)

The same engine can also be driven through an explicit `ComposeScope&`. This
form still works and is tested, but new code should use the API above.

```cpp classic-api
#include <miune/app.hpp>
#include <miune/core/widgets.hpp>
using namespace miune;

int main() {
    const State<int> count{0};   // observable state
    const auto screen = [count](ComposeScope& s) {
        Column(s, Modifier{}.fillMaxWidth().padding(24), [count](ComposeScope& c) {
            Text(c, "Hello Miune", Font{"Segoe UI", 26, FontWeight::Bold});
            Button(c, "Click me", Modifier{}.clickable([count] {
                count = count + 1;
            }));
            if (count > 3)   // conditional content
                Text(c, "More than three clicks!", Font{"Segoe UI", 14}, Colors::success);
        });
    };
    return App({.title = "My app", .width = 640, .height = 480}, screen).run();
}
```

Section lambdas should **capture state by value** (the handles share their
storage) and take the scope as a parameter: they may be invoked after the
enclosing frame has returned.

## How it maps to Compose

| Jetpack Compose            | Miune                                         |
|----------------------------|-------------------------------------------------|
| `@Composable fun`          | section: a function returning `Element`         |
| `mutableStateOf`           | `watch`, or `State<T>` outside of a section     |
| `remember`                 | `keep<T>(args...)`, `keepResultOf(function)`   |
| `MutableStateFlow`         | `CrossThreadState<T>` (written on any thread)        |
| `produceState`             | `startSectionThread(f)` (on a thread of its own) |
| slot table / groups        | `Group` per section call site                |
| recomposition              | dirty groups re-run in `Composer::update()`     |
| `Modifier` chain           | `Modifier{}.padding(..).clickable(..)...`       |
| `measure` / `place`        | `Node::measure(constraints)` / `place(x,y)`     |
| keyed reconciliation       | `Modifier{}.key("id")` (positional by default)  |
| `LaunchedEffect`           | `startSectionCoroutine(fn, args...)`            |
| `animate*AsState`          | `animateTo(target, duration)`                   |
| `Canvas(modifier) { }`     | `DrawArea(modifier, onDraw)`                    |
| `withTransform { }`        | `d.pushTransform(m)` / `d.popTransform()`       |
| — (chart libraries)        | `LinePlot(series, options, modifier)`           |
| `drawPath` (filled)        | `d.fillPolygon(points, c)` / `d.drawMesh(mesh, c)` |
| `Stroke(..)`               | `StrokeStyle{.width = .., .dash = {..}, ..}`    |
| `MaterialTheme { }`        | `App({.theme = NightRed()}, ...)`, `windowTheme()` |
| `MaterialTheme.colorScheme`| `currentTheme()` (e.g. `currentTheme().primary`) |

## Using Miune in another project

See [docs/consuming.md](docs/consuming.md). In short:

```cmake
find_package(Miune 0.2 REQUIRED)
target_link_libraries(app PRIVATE Miune::win32)   # windowed app (Windows)
target_link_libraries(app PRIVATE Miune::core)    # header-only core, any platform
```

- `Miune::core`: the backend-agnostic, header-only core. `#include <miune/miune.hpp>`.
- `Miune::app`: what an app links on every platform. It is `Miune::win32` on Windows; on
  Linux it is the Wayland window (`App`) and pictures without a window (`OffscreenView`).
- `Miune::win32`: the window (`App`, in `<miune/app.hpp>`) and `D2DCanvas`, Windows only. Brings
  `Miune::core` and the system libraries with it.
- `Miune::vulkan`: the Vulkan canvas, present when the package was built with the Vulkan SDK.
  The config file finds Vulkan for you. `App` draws with it; where Vulkan cannot start,
  Direct2D draws and `onError` is told. `{.backend = Backend::D2D}` asks for Direct2D.
- `MIUNE_VERSION_*` macros live in `<miune/version.hpp>`, generated from the
  CMake project version. `MIUNE_VERSION_STRING` carries the pre-release
  marker, so `main` reads "0.2.0-dev" and a release "0.2.0".

### How fast a screen is

`miune_benchmark` measures realistic screens (the demo, long lists, a plot with 150 000
points, much text, a long text being edited) with no window, and prints the median time to
rebuild, lay out and paint each, and of the frame after one ordinary change:

```
miune_benchmark                 every screen
miune_benchmark --only plot     one of them
```

Compare runs of one machine only. The tests run it with `--quick`, which only checks that a
screen at rest is neither laid out nor drawn again.

## Layout

- Core library: header-only (`include/miune/core`), backend-agnostic.
- Win32 backend: `include/miune/backend/win32` + `src/backend/win32`.
- A `Canvas` interface separates rendering from the engine; a recording
  canvas drives the headless tests.

## Roadmap

- Undo in text fields
- Multi-line IME composition
- Drag-and-drop
- Gradients
- Multiple windows / multi-composition state routing
- D3D11/DXGI swap-chain backend for even lower-level control

## License

MIT (this project is a from-scratch educational implementation; not affiliated
with or derived from JetBrains/Google code).
