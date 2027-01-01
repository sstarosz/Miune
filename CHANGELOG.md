# Changelog

All notable changes to Miune are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
While the version is 0.x, a minor release may break the API.

## [Unreleased]

### Fixed

- **One height for controls:** a `Button`, `TextField`, `NumberField`, `Dropdown`, `MenuButton` and
  `SegmentedButtons` beside each other are equally tall. A text field was lower than the button
  next to it.
- **Old pictures in the window:** when an element appeared, went away or changed its size, the
  elements it moved stayed on screen where they were, while clicks went to their new places. They
  are drawn again now. So are the focus rings of a `Checkbox` and a `Slider` that went away, and
  the scrollbar of a `ScrollColumn` or `ScrollRow` with new content.
- **Demo:** its window scrolls, so all of it can be reached, and its shopping list has items to add,
  tick and remove. The plot of the drawing example takes the height that the window has.
- **Room for the scrollbar:** in a `ScrollColumn`, a `LazyColumn` and a `ScrollRow` the content
  that overflows ends beside the scrollbar, not under it. It gets 12 less of the width, or of
  the height in a `ScrollRow`.
- **Leftover borders:** the focus ring of a button, the edge of an open list and a wide border
  left thin lines behind in the window when they went away.
- **Plot bands:** a band of one color is filled between its two lines also where they cross;
  parts were missing, and others lay outside the lines.
- **NumberField keeps its value:** only an edit writes it. Moving the caret or pressing Enter
  wrote back the rounded number on show. A large number now shows all of its digits.
- **Demo:** the cards have a gap between them; they touched each other.
- **LazyColumn flicker:** the first frame, and the one after a part around the list changed or
  the window grew, showed only the first items of the list.
- **Hidden parts:** when an `If` hides its part, the parts after it keep their own values. They
  took over what the hidden part kept, or lost theirs. Two sections that take turns, as in
  `If(open, Details, Summary)`, no longer share what they keep either.
- **Children stay inside their parent:** a child that fills a parent with
  `fillMaxWidth(0.5f)`, or with a size larger than the room it is in, ended up larger than
  that parent. The items of a `LazyColumn` with a width of its own did too.
- **A focus that can be seen:** everything with a `clickable` modifier shows the focus ring, such
  as a card or a list item, not only buttons, switches and checkboxes. On a button or switch in
  the theme's primary color the ring was invisible; it now has a line inside.
- **Tab scrolls:** `ScrollColumn`, `ScrollRow` and `LazyColumn` scroll to what `Tab` focuses.
- **Held `Enter` or `Space`** on a button clicks it once.
- **A click on a disabled `Button`, `Checkbox`, `Switch` or `Slider` does nothing:** it ran the
  `clickable` of the element's own `Modifier`, or that of the card or the row under it.
- **The wheel goes on to the page:** over a list that has no more to show, or is too short to
  scroll, the wheel scrolls the `ScrollColumn` around it. It did nothing there.
- **Widgets with too little room**, as in a small window, draw nothing beside themselves: the
  cursor of a `TextField` and a `TextArea`, the focus ring of a widget with no width, and the
  content of a `ScrollColumn` that is lower than its padding. The text of a `TextArea` lower
  than a line no longer jumps from frame to frame.
- **The wheel over an open `Dropdown`** whose list has no more to show leaves the option that the
  arrow keys marked.
- **Two clicks on a `Checkbox` before the next frame** tick it and clear it again. They counted
  as one.
- **Lost Vulkan device:** after a driver restart the window draws again; it stayed frozen.
- **Any item in a LazyColumn:** with an item that is `Element::none()`, the list redrew without
  end and the items after it moved up.
- **Covered scrollbars take no press:** a press on an element over a scrollbar, such as an open
  `SidePanel`, or where a list is scrolled out of an outer one, moved the hidden scrollbar.
- **Clean-up order:** when a section leaves the screen, the sections inside it are destroyed
  before what it keeps itself. When the window closes, everything is destroyed before
  `App::run()` returns, not when the `App` goes. `Composer::close()` does it.
- **A text replaced while it is selected:** when the app writes a shorter text to a `TextField` or
  `TextArea`, the caret and the selection shrink to it. The next letter ended the program.
  Text that is not UTF-8 no longer ends or stops it either.
- **Wrapped lines of a TextArea start with a word:** where a word ended right at the edge, the
  space after it began the next line.
- **Moving over wrapped lines in a TextArea:** Down stopped at the start of a wrapped line and a
  click there put the caret on the line above. A click right after the app wrote a shorter
  text read past its end.
- **Examples in the README:** the ones for `Image` and tooltips did not compile, and those for
  Grid and SidePanel had no end. The tests now compile every C++ example there.

### Changed

- **Themes belong to the window:** `App({.theme = NightRed()}, MainScreen)` sets the one it starts
  with, and `windowTheme()` switches it from any section, as in
  `Dropdown(windowTheme(), Option(Theme::Dark(), "Dark"), ...)`. The window behind the content
  and, on Windows, the title bar take its colors too. `WithTheme` is gone.
- **An app follows the system:** `Theme::System()` is the default, so an app is dark where Windows
  is. For one with fixed colors, set `.theme = Theme::Light()`. On Linux it is light for now.
- **`TextColumn`:** the column of a `Table` of plain text is now called `TextColumn`;
  `TableColumn` is a column of a table of objects. `Table({{"Name"}, ...}, rows)` stays.
- **One order for arguments:** what an element shows, its options, the `Modifier`, then its
  children. `LinePlot(series, options, m)`, `Image(bitmap, scale, m)`,
  `Slider(value, {.min = 0, .max = 4}, m)`, `LazyColumn(count, height, m, row)` and
  `SidePanel(open, options, m, content)` moved. The options may be left out before a `Modifier`,
  and a `Modifier` after a child of a `Column` or `Row` does not compile, with an error that says so.
- **Colors of a Button and a Switch** come from the theme. `ButtonStyle::Danger` is the red one.
- **Text wraps:** a `Text` with a limited width breaks between words and is as tall as its
  lines. It stayed on one line and was drawn over what is beside it. In a `Row` that is full
  the widest texts wrap first, and buttons keep their size.
- **`Text(text, font, color)` is now `Text(text, {.font = font, .color = color})`.** A `Modifier`
  alone may follow the text: `Text(text, Modifier{}.weight(1))`.
- **Checkbox and SidePanel pointer:** the mouse pointer over a `Checkbox` and over the bar of a
  `SidePanel` is the arrow, as over a `Button`; it was a hand.
- **`LaunchedEffect(0, block)` is now `startSectionCoroutine(block)`**, and the block returns a
  `SectionCoroutine` instead of an `Effect`. The name says that it is not a thread, next to
  `startSectionThread`. The header is `miune/core/section_coroutine.hpp`. In a `Composer`,
  `runEffects()` is `runCoroutines()`, and `nextEffectDeadlineMs()` is `nextCoroutineDeadlineMs()`.
- **`elementRoot(fn, args...)`** does not compile when `fn` takes a `T&`, as `Section`: the change
  was lost.
- **`startSectionCoroutine(ShowForAMoment, selected, shown)`** takes a function and its arguments, as
  `Section` does, and starts again when an argument changes. The form with a key before the
  function is gone: `startSectionCoroutine(selected, block)` does not compile.
  Neither does a call in a function that returns no `Element`, as with `watch`.
- **Names that say what happens:** `store<T>(args...)` is now `keep<T>(args...)`,
  `storeResultOf(load)` is `keepResultOf(load)`, and `SharedState<T>` is `CrossThreadState<T>`. The headers are
  `miune/core/keep.hpp` and `miune/core/cross_thread_state.hpp`.
- **One word to read a state:** `value()`, or the state itself, as in `count + 1`. `get()`, `*count`
  and `count->set(5)` are gone: write `count.value()` and `count.set(5)`. A `CrossThreadState` is read
  with `copy()` only, so that the lock and the copy show, and `total = total + 1`, which could lose
  a step of another thread, does not compile.
- **`CrossThreadState` has `+=`, `-=`, `++` and `--`**, as in `std::atomic`: each
  is one step, so no step of another thread is lost.
- **Section:** a function that returns an `Element` is now called a section everywhere, and
  `Composable(fn, args...)` is now `Section(fn, args...)`.
- **Arguments of a section:** `Section(fn, args...)` does not compile when `fn` takes a `T&`. It
  changed a copy, and the change was lost.
- **`ForEach` takes a key:** `ForEach(ships, keyedBy(&Ship::id), ShipRow)`. What a row keeps
  follows its item; it moved to another row when an item was removed. Each row is a section, so
  a lambda for it captures by value. `ForEach` without a key does not compile.
- **No vector of elements:** `Column`, `Row`, `Box`, `Grid`, `ScrollColumn` and `ScrollRow` do
  not take a `std::vector<Element>`. Write the list with `ForEach` or `For`. `For` makes each
  element a section too.
- **No global state:** `mutableStateOf(value)` and the store with string names, `state("name")`
  and `key<T>("name")`, are gone. Put state for the whole app in the top section with `watch`.
  `main()` and tests write `State<int> count{0}`.
- **Fonts of the theme:** `currentTheme().title`, `body`, `label` and `caption` are now
  `titleFont`, `bodyFont`, `labelFont` and `captionFont`. The old names read as strings.
- **Faster TextArea:** a line is wrapped with about ten text measurements, not one for each
  character of it.
- **Switch flips its State:** `Switch(darkMode)` works by itself, and
  `Switch(value, onChange)` is for a value kept elsewhere. A switch that nothing would flip
  no longer compiles. `{.enabled = false}` dims it. It takes its colors from the theme only.
- **Slider options:** `Slider(speed, {.min = 0.5, .max = 4, .step = 0.5})` replaces
  `{.min = 0.5, .max = 4, .steps = 6}`. `step` is the distance between two stops, not the number of
  stops between the ends. It takes a `State<double>` too, or a value with `onChange`. Arrows go
  to the next stop, also from between two. `{.enabled = false}` dims it.
- **Legend that switches series:** `PlotSeries::visible` takes a `State<bool>`, and a click on
  the legend entry flips it. `PlotOptions::onToggle`, which named the series by index, is gone.
- **Window settings:** `App({.title = "Demo", .width = 860, .height = 1140}, MainScreen)` takes
  `AppOptions` in place of a `Modifier`, so an option that a window does not have no longer
  compiles, nor does a `title` on an element. `AppConfig` is gone; `onError` is in `AppOptions`.
  On Windows the size is now that of the content, as on Linux: it was that of the whole window, with its
  title bar.
- **`LazyColumn` is one Tab stop:** the arrows, `PageUp`, `PageDown`, `Home` and `End` go from item
  to item, also to those not on screen. `Tab` leaves the list.
- **The focus ring is for the keyboard:** a click still focuses a button, but shows no ring. A
  widget of your own draws its focus when `Node::focusVisible` is set, or returns where the ring
  goes from `Node::focusRing()`. `ButtonNode` and `SwitchNode` have no `focusColor`.
- **One App header:** `App` is in `<miune/app.hpp>`, not `<miune/backend/win32/app.hpp>`, and no
  longer brings `<windows.h>` with it. `app.hwnd()` is now `app.nativeWindow()`, a `void*` to
  cast to `HWND`.
- **Vulkan by default:** `App` draws with Vulkan. Where Vulkan cannot start, or Miune was built
  without it, Direct2D draws instead and the error handler is told. An app no longer needs
  `vulkan-1.dll` to start. `{.backend = Backend::D2D}` asks for Direct2D, as `--direct2d` does in
  the examples, in place of `--vulkan`.
- **Faster text:** the Vulkan canvas keeps what it laid out, so a text that is measured or
  drawn again costs little, and text that is out of sight is not laid out to be drawn.

### Added

- **Arguments for the view of a `Tab` and the content of a `SidePanel`:**
  `Tab(Page::map, "Map", MapView, ships, selected)` and
  `SidePanel(open, {.title = "Settings"}, SettingsForm, units)`, as in `Section(fn, args...)`.
- **`keepResultOf(loadChart, file)`** calls `loadChart(file)`, and again when `file` changes.
- **Pictures in another theme:** `OffscreenView`, `renderToBitmap` and `saveScreenshot` take a theme
  as their last argument. They are light without one.
- **Copy and paste:** `Ctrl+C`, `Ctrl+X` and `Ctrl+V` in every text field. `copyToClipboard(text)`
  and `clipboardText()` do the same for an app's own button.
- **Animation:** `animateTo(target, 150ms)` moves a number, a `Color` or an app's own quantity to
  a new target instead of jumping there, with an `Easing`. Nothing is redrawn once it has arrived.
- **`test::Scene::outOfReach()`:** the elements that the edge of the window cuts off and nothing
  scrolls to. A test clicks through every example and checks this at several window sizes.
- **Tables of objects:** `Table(opened, recordings, keyedBy(&Recording::id), TableColumn("Name",
  &Recording::name), ...)` shows a field of each object in a column. A click on a header
  sorts, a click or the arrow keys select a row, and the rows scroll below the header.
  `styledBy(function)` gives a cell its text color, background and border, or a whole row
  its colors, and
  `{.evenRows = color}` colors every second row.
  The new example `miune_table_demo` shows it.
- **Dialog:** `Dialog(asking, {.title = "Delete the route?"}, Text(...), DialogButton("Cancel"),
  DialogButton("Delete", deleteRoute, ButtonStyle::Danger))`, over the window until it is
  answered. `Node::isModal()` does it, for any element.
- **Menu bar:** `MenuBar(Menu("File", {MenuItem("Save", save)}), Menu("View", {...}))`, a strip at
  the top of a window. An open menu follows the pointer, and a click keeps the focus in the text.
  Example: `miune_menus_demo`.
- **Menus:** `MenuButton("Route", {MenuItem("Save", save), ...})` and
  `Modifier::contextMenu({...})`, with shortcuts, check marks, disabled items and dividers.
- **`Shortcut`:** a key with its modifiers, `Mods::Ctrl + Key::S`, and the text of it.
  `Key::ContextMenu` is the menu key.
- **Spacing:** `Column({.spacing = 8}, ...)` and `Row({.spacing = 8}, ...)` keep their children
  that far apart, in place of a `Spacer` between each two.
- **Text that ends in "…":** `Text(name, {.maxLines = 1})`.
- **Text to the center or the end:** `Text(name, {.align = TextAlign::Center})`. A `TableColumn`
  takes `Center` too.
- **Section threads:** `startSectionThread(f)` starts a thread that belongs to a section, and
  `prepareSectionThread(f)` makes one that waits for `startThread()`. The function publishes
  values, and the section reads the newest with `value()`, without a copy. The thread ends with
  the section at the latest. Its exceptions go to the error handler, and so does an end that
  holds up the window for more than 100 ms.
- **`worker.stopToken()`** gives a section thread's `std::stop_token` to a wait of the app's own,
  which then ends with the section and needs no time limit.
- **`WorkerThread<>`** is for a section thread that shows nothing: it has no `publish()`, and
  its `SectionThread<>` no `value()`.
- **`watch()`, `keep()` and `startSectionThread()` work in an `if`.** They took the
  value of the call after them. What they keep is destroyed when the `if` turns off.
- **`startSectionCoroutine()` works in an `if`.** Turning one on started the coroutine after it a second
  time, and reset what the sections below it keep. The same call twice in one run of a section, as in a
  loop, is an error, and so is a call outside of a section, which did nothing.
- **`watch()` and `keep()` in a helper function do not compile**, unless it returns an `Element`. The same
  goes for a global. The same `watch()` or `keep()` twice in one run of a section, as in a
  loop, is an error.
- **`LazyColumn` and `WithTheme` keep their own state** when another one before them in the
  section comes or goes.
- **Mistakes that are errors now:** a `watch()`, `keep()` or `startSectionThread()` in an action,
  and a `State` on the screen that another thread writes. They
  gave wrong values or a crash; now each one throws a `std::logic_error` that says what to write
  instead.
- **A window on Linux:** `App` opens a Wayland window, with the desktop's title bar, mouse
  and touchpad, keyboard with key repeat, AltGr and accents, and the desktop's pointers. It is sharp at any screen scale. It is in
  `Miune::app`, needs `libdecor` and `xkbcommon`, and draws with Vulkan. The examples run there.
- **SplitRow and SplitColumn:** `SplitRow(Pane(listWidth, List), Pane(Content))`, panes with a
  divider to drag between them. Each pane but one has a size, a `State<int>`; the other takes the
  rest. The arrow keys move the divider that has the focus. `{.shown = logShown}` hides a pane.
- **Vulkan without a window:** `VulkanCanvas::initOffscreen(width, height, scale)` draws into a
  picture in memory and `pixels()` reads it back, as with `D2DCanvas`. The Vulkan canvas now
  builds on Linux too. Its header no longer
  includes `<windows.h>`.
- **`OffscreenView` on Linux:** `OffscreenView`, `renderToBitmap` and `saveScreenshot` draw
  there with Vulkan, and `miune_screenshots` runs. Their header moved to
  `<miune/backend/offscreen.hpp>`, and they are in the new target `Miune::app`, which an app
  links on every platform.
- **Text on Linux:** the Vulkan canvas draws text with fontconfig, HarfBuzz and FreeType, with
  the user's smoothing settings. "Segoe UI", the default font, stands for the desktop's
  sans-serif font there.
- **What a section keeps:** `watch(value)` redraws on a change, `watchAcrossThreads(value)`
  may also be written by any thread, `keep<T>(args...)` keeps an object that never redraws,
  and `keepResultOf(load)` calls a function once and keeps its result, only to read.
  They replace `remember`, `rememberState` and `rememberSharedState`, which are gone. A
  kept object needs neither a copy nor a move, and the last one made is destroyed first.
- **Words for a state:** `value()` looks at a `State` without a copy, `update(fn)` changes it
  in place, and `copy()` makes a copy; `set(v)` writes, as before. A `CrossThreadState` has
  `set`, `update` and `copy`, but no `value()`, since another thread may write it.
- **A `State` acts as its value:** `count += 1`, `-=`, `++` and `--` change it, and
  `std::format("{}", count)` prints it. `const Track& now = track;` no longer copies the value.
- **Hidden plot markers:** `{.y = 30, .label = "Limit", .visible = showLimit}` shows a marker
  only when it should, as `visible` does for a series.
- **`Title` and values in a `Text`:** `Title("Device")` is a heading in the theme's title font.
  `Text("{:.1f} °C", celsius)` puts values into a text as `std::format` does, checked by the
  compiler.
- **Self-contained examples:** each example is one `main.cpp`, with its UI and its window
  host together; `examples/demo/demo_ui.hpp` is gone. `examples/README.md` shows a
  picture of each, which `--screenshot FILE` draws with no window.
- **`saveScreenshot`:** `saveScreenshot(root, width, height, path)` draws a composition into a
  PNG file, with no window.
- **SidePanel slide:** the panel slides out of its bar and back in, and the scrim fades with
  it. `Node::childClip()` lets a container cut where its children are drawn and clicked.
- **Band sides:** `PlotBand::above` and `below` tint where `from` is above `to` and where
  it is below, each with its own legend entry.
- **SidePanel focus:** the focus moves into the panel as it opens and back to the bar as it
  closes; over the content, Tab stays in the panel. `Composer::focusAfterLayout(node)` and
  `Node::keepsFocus()` do it, for any element.
- **Comparing runs in a plot:** `PlotSeries::group` names a run once in the legend,
  and `PlotOptions::bands` fills between two series: `{.from = model, .to = trial}`.
- **SidePanel:** `SidePanel(settingsOpen, {.title = "Settings"}, SettingsForm)`, a panel at
  the edge that folds into a bar, docked beside the content or over it.
- **`Composer::viewport()`:** the size of the window.
- **Marker shapes:** a point marker takes `.shape = MarkerShape::Cross`, `Square`, `Diamond`
  or `Triangle`, to tell kinds of points apart. `Circle` stays the default.
- **Checkbox:** `Checkbox(showModel, "Show model")`, a box with a check mark and its label;
  a click on either, or Space, toggles it.
- **Hover without a pointer handler:** `Modifier::hoverBackground(color)` for the look and
  `Modifier::onHover(fn)` for an app that needs to know. Both count the pointer over a child
  as over the element.
- **Grid:** `Grid({.minCellWidth = 220, .spacing = 12}, cards)` lays items out in rows
  that wrap, as many columns as fit, cells sharing the width.
- **NumberField:** `NumberField(rate, {.unit = "°/s", .min = 1, .max = 10})`, a number with
  its unit and range, an error shown under it, and Up and Down to step.
- **`Node::onBlur`:** called when a node loses focus.
- **`Alignment` for a child in a `Box`:** `Modifier{}.align(Alignment::TopEnd)` places it on
  both axes, such as a button in the corner of a chart. `Row` and `Column` use the part across
  them.
- **Button with an action and a style:** `Button("Step", step, ButtonStyle::Secondary)`,
  with `Primary`, `Secondary` and `Text` looks from the theme, `selected` for a
  button that stays on and `enabled = false` for a dimmed one.
- **Typed choices:** `Dropdown`, `SegmentedButtons` and `RadioGroup` take
  values of the app's own type, like `Tabs`: `Option(Speed::ten, "10x")`, or a
  list of items with how each reads (`Dropdown(shipId, ships, &Ship::id, &Ship::name)`).
  The index forms stay.
- **Plot markers:** `PlotOptions::markers` draws vertical lines (`.x`),
  horizontal lines (`.y`) and points (both) over the series, each with an
  optional short label and its own color, such as events, the time a playback
  has reached, a limit or a peak.
- **Marker labels above a plot:** `PlotOptions::markerLabels =
  PlotMarkerLabels::Above` draws the labels of vertical markers in a strip
  above the plot area, moved apart where they would overlap.
- **Dashed plot lines:** `PlotSeries::dash` draws a series dashed, with the
  same pattern, fitted to two dashes, in its legend entry.
- **Second plot axis:** `PlotSeries::axis = PlotAxis::Right` reads a series
  against a y axis on the right, with its own range (`minY2`, `maxY2`)
  and `y2Title`.
- **Plot axis titles:** `PlotOptions::xTitle` and `yTitle`, such as "Time (s)",
  centered under the x labels and above the y labels.
- **Plot series on and off:** `PlotSeries::visible` hides a line but keeps its
  legend entry, dimmed. An entry that can be clicked has a hover veil.
- **Tables:** `Table({{"Name"}, {"Value", TextAlign::End}}, rows)` lines up
  text in columns under a header row, each column as wide as its widest cell.
- **Screenshots tool:** `miune_screenshots` draws a scene for each kind of
  element into PNG files with no window (`--out`, `--only`, `--scale`, `--list`).
- **Plot axis titles:** `PlotOptions::xTitle` and `yTitle`, such as "Time (s)",
  centered under the x labels and above the y labels.
- **Tooltips:** `Modifier::tooltip(text)` shows the text in a small box near
  the pointer once it has rested on the element for half a second, until it
  leaves or a button or key is pressed. Long text wraps. The window host now
  also arms its coroutine timer after input, so waits that input starts run.
- **Pictures without a window:** `renderToBitmap(root, width, height, scale)`
  and `OffscreenView` (`<miune/backend/win32/offscreen.hpp>`) draw a UI into a
  `Bitmap` with Direct2D and DirectWrite, as a window does, but with no window;
  an `OffscreenView` also takes input and runs frames, popups included.
  `D2DCanvas::initOffscreen` and `pixels()` underneath.
- **Writing PNG files:** `savePng(bitmap, path)` and `encodePng(bitmap)`.
- **Tabs:** `Tabs(page, Tab(Page::map, "Map", MapView), ...)` switches between
  views. Each tab names its value (an enum, a number, anything comparable), its
  title and its view; only the selected view is built. `TabRow` shows only the
  titles, for tabs apart from their views. Both take a `State` of the value, or
  the value and an on-select function; one `Tab` stop, the arrows, `Home` and
  `End` switch tabs.
- **Command line:** `miune::Arguments` reads the command line into a plain
  struct: each field is an option named after it (`listScenarios` is
  `--list-scenarios`), with its initial value as the default. A `bool` is a
  flag; numbers, strings, `enum class` words, and `std::optional` and
  `std::variant` of those are values. `describe(o.field, "...")` adds help text.
  `parse` returns `std::expected<Parsed, std::string>`, with `Parsed::Help` for
  the built-in `--help` and errors that name the option and point to `--help`.
  `help()` writes the usage, a summary and one aligned line per option with
  the defaults. The standard library only, in `<miune/core/arguments.hpp>`.
- **Custom drawing:** `DrawArea(Modifier, onDraw)`, an element the app draws
  itself through a `DrawScope` with local coordinates, clipped to the element.
  States and the theme read in `onDraw` repaint it when they change.
- **Pointer input:** `Modifier::pointerInput(handler)` with press, release,
  click (also double click), drag, move, leave, wheel and cancel events for the left, right and middle
  button, in the element's coordinates and with the held modifier keys.
- **2D transforms:** `pushTransform(Affine2D)` / `popTransform()` on `Canvas` and
  `DrawScope` move, scale and rotate everything drawn in between, on both
  backends. `Affine2D` composes with `*` and has an `inverse()` that maps the
  mouse back to the content.
- **Fractional drawing coordinates:** the drawing calls also take a `RectF`, and
  `drawText` a `Point`. A custom `Canvas` that only has the whole-DIP calls
  keeps working and draws at the nearest DIP.
- **Filled polygons and meshes:** `fillPolygon(points, color)` and
  `drawMesh(mesh, color)` on `Canvas` and `DrawScope`. A `Mesh` is built once,
  from rings with holes and islands or from triangles, and the GPU keeps it
  between frames.
- **Strokes:** `drawPolyline` takes a `StrokeStyle` with width, dashes, joins and
  caps. `strokePolygon`, `strokeCircle` and `strokeArc` draw closed lines,
  circles and arcs with it. A custom `Canvas` that only has the plain
  `drawPolyline` keeps working and draws them solid, or one dash at a time.
- **Data from other threads:** `CrossThreadState<T>` can be written on any thread and
  wakes the window, which shows the newest value once per frame. `App::post(fn)`
  runs a function on the UI thread. A custom host calls `Composer::runPosted()`
  when the `Composer::setPostWake()` callback asks for it.
- **Line plots:** `LinePlot(series, Modifier, options)` draws one or more lines
  with labeled axes, a grid and a legend. The y axis follows the visible data or
  has fixed ends, and `PlotOptions::window` shows only the newest part of the
  data and rolls along. `PlotSeries::keepLast(span)` drops points that are too
  old to be seen.
- **Choice widgets:** `Dropdown`, `SegmentedButtons` and `RadioGroup` pick one of
  several options. The index of the selected one is in a `State<int>`, or is
  passed with an `onSelect` callback when the app keeps it. They work with the
  mouse and the keyboard.
- **Popups:** a custom `Node` can show something on top of the whole window with
  `Composer::openPopup()`, and learns where it is hovered and clicked through
  `onHover` and `onClick`.
- **Keyboard shortcuts:** `Modifier::shortcut(key, fn)` and the general
  `Modifier::onKey(handler)`. A shortcut names a key (`Key::F5`,
  `Key::S` with `Mods::Ctrl`) or the character a key types (`Char{'+'}`).
  Keys go to the focused widget first, and a focused text field keeps the keys
  that type. Alt keys and F10 reach them too.
- **Images:** `Image(bitmap, Modifier, ContentScale)` shows a picture. It is
  one DIP per pixel and shrinks to fit. `ContentScale` is `Fit`, `Crop`,
  `FillBounds` or `None`.
- **PNG files:** `loadPng(path)` and `decodePng(bytes)` read every kind of PNG
  into a `Bitmap`, with no extra library. A broken file gives an empty
  `Bitmap` and an error message.
- **Mouse pointer:** `Modifier::cursor(Cursor)` sets the pointer over an
  element and the elements inside it: an arrow, a hand, open and closed grab
  hands, a crosshair, the I-beam, move and resize arrows, wait and not-allowed.
  The pointer of a pressed element stays until the release. Text fields show
  the I-beam by themselves. `Composer::cursor()` tells a host which to show.
- **Testing without a window:** `miune/testing/recording_canvas.hpp` has
  `test::RecordingCanvas`, which keeps the drawing calls, and `test::Scene`,
  which runs a composition on it, clicks, and gives each node's bounds.
  `Composer::rootGroup()` gives read access to the tree.
- `miune_live_demo`, an example that plots live data from a worker thread.
- `miune_drawing_demo`, an example plot drawn with `DrawArea` that can be panned
  and zoomed. It shows a grab hand over the plot.
- **Benchmark:** `miune_benchmark` measures how long realistic screens take to build, lay out and
  draw, and checks that a screen at rest does no work.

### Changed

- **C++23:** Miune now needs C++23 (`cxx_std_23` on `Miune::core`), so a
  project that uses it is compiled as C++23 too. CI builds with MSVC and GCC.
- **Version:** `main` carries the next version with a pre-release marker:
  `MIUNE_VERSION_STRING` is "0.2.0-dev" and the new `MIUNE_VERSION_PRERELEASE`
  is "dev". `find_package(Miune 0.2)` finds it, so an app can follow `main`.
- `weight()` works as in Compose: the weighted children of a `Row` or `Column`
  split the space the others leave, whatever the size of their content. Two
  children with `weight(1)` are now equally big. Before, each got the size of
  its content plus a share of what was left.
- A `const State` can be written, so a lambda that captured one no longer needs
  `mutable`: `clickable([count] { count = count + 1; })`.
- `Composer::handleMouseDown` / `handleMouseUp` take the button, and all mouse
  handlers the modifier keys, as optional arguments. The new
  `Composer::handleMouseCancel` ends a press whose release will not arrive.
- A rect passed to a `Canvas` as bare braces needs its type now:
  `cv.fillRect(Rect{0, 0, 10, 10}, c)`. `DrawScope` takes braces as before.
- The Vulkan canvas antialiases the edges of shapes like Direct2D, and draws
  strokes exactly centered on the edge. Rotated images have smooth edges too.
- The Vulkan canvas renders with 4x multisampling, which takes more GPU memory.
- `drawPolyline` cuts off a corner whose point would be longer than 4 line
  widths, where Direct2D drew a spike. Corners are pointed on Vulkan too.
- **Strong key types** in `miune/core/key.hpp`: `Key` is an `enum class` (with
  all letters, digits `D0`..`D9`, `F1`..`F12`, `PageUp`, `PageDown` and
  `Insert`), and the modifier keys are a `Mods` type (`Mods::Shift | Mods::Ctrl`)
  instead of an `int` bitmask. `Key::ModShift` & co. are now `Mods::Shift` & co.
  `PointerEvent::mods` and the `mods` of the `Composer` mouse functions are
  `Mods` too.
- **`Image` is now `Bitmap`**, so the name `Image` is free for the element.
  Copies of a `Bitmap` share their pixels; writing through `rgba()` copies them
  first.
- The golden PNG files of the visual tests had no zlib checksum. They are valid
  PNG files now, with the same pixels.
- `Node::handleKeyDown` takes a `KeyEvent`. `Composer::handleKeyDown` takes a
  `KeyEvent` or a `Key` with optional `Mods`, character and repeat flag, and
  returns whether the key was used.

### Fixed

- **Plot labels with fixed ends:** a short `LinePlot` with fixed ends on a y
  axis (`minY`/`maxY`, `minY2`/`maxY2`), such as -40..40, showed only "0"
  there: it now takes smaller steps until there are at least two labels.
- **Fixed sizes:** the children of a node with a fixed `size`, `width` or
  `height` get that size, less the padding, as their room. `fillMaxHeight()` in
  a `Row(Modifier{}.height(58))` now fills the row, also inside a
  `ScrollColumn`, where it got no height before.
- **fillMaxHeight in a Column:** a child with `fillMaxHeight()` in a `Column`
  with a bounded height takes the height left below the children before it,
  where it got none before. The same for `fillMaxWidth()` in a `Row`. `Tabs`
  under a title now fills the height below it.
- What is inside a `weight()` child of a `Row` or `Column` is laid out for the
  size the child ends up with, so for example a `fillMaxWidth()` `DrawArea` in
  a weighted `Column` of a `Row` is no longer 0 wide and never drawn.
- A weighted `ScrollColumn` or `LazyColumn` with more content than fits gets the
  space that is left and scrolls. It was as tall as its content.
- The Vulkan canvas draws images larger than 254 pixels. It used to skip them.
  Images larger than the GPU allows are scaled down first.
- The headers compile in a C++23 project. `miune/core/node.hpp` and
  `composer.hpp` destroyed a `std::unique_ptr` of a type that was still
  incomplete, which MSVC 14.52 and Clang reject there.
- Content scrolled out of a `ScrollColumn`, `ScrollRow` or `LazyColumn` took the
  clicks of the widgets above or below the viewport.
- A button held while the window lost the mouse (Alt+Tab, a dialog) stayed
  pressed.
- `Escape` closed the window even when it only meant to drop the focus.
- At a fractional display scale, a widget that shrank could leave a thin line
  behind.
- Vulkan: a translucent polyline was darker at its corners, and a frame with
  very many shapes was not drawn at all.
- Vulkan: text disappeared for good once the glyph atlas was full, and when it
  was larger than about 200 pixels. Enlarged images faded out at their edges,
  and a clip let one more row and column of pixels through.
- Vulkan: GPU memory leaked each time the window was resized, and two uploads of
  text or images in a row were not synchronized.

## [0.1.0] - 2026-12-10

First public release.

### Added

- **Declarative UI core** (header-only, C++20): widgets are functions that
  return an `Element`. Observable `State`, `remember`, targeted recomposition
  of the sections that read a changed state, and keyed reconciliation. A classic
  `ComposeScope&` API is included as legacy.
- **Widgets and layout:** `Column`, `Row`, `Box`, `Spacer`, `Text`, `Button`,
  `Switch`, `Slider`, `TextField`, `TextArea`, `ScrollColumn`, `ScrollRow` and
  `LazyColumn`, with modifiers for padding, size, weight, alignment,
  background, border and clicks.
- **Effects:** `LaunchedEffect` runs C++20 coroutines with `delay()` and
  `withFrameMillis()` / `withFrameNanos()`.
- **Theming:** light and dark themes through `WithTheme` and `currentTheme()`.
- **Input:** mouse, wheel and precision touchpads, keyboard focus traversal,
  text editing with selection.
- **Error handling:** exceptions from user code are reported through
  `AppConfig::onError` instead of ending the app.
- **Windows host:** `App` with a Direct2D and DirectWrite canvas, per-monitor
  DPI, and repaints limited to what changed.
- **Vulkan canvas** (optional, Windows only), with text rendered to match
  Direct2D.
- **CMake package** `Miune` with the targets `Miune::core`, `Miune::win32` and
  `Miune::vulkan`. The core also builds on Linux.

### Known limitations

- Text fields have no clipboard, undo or multi-line IME composition yet.
- `LazyColumn` needs items of a fixed height.
- Windows is the only platform with a window host.
