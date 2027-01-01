# Design decisions

Why the API is the way it is, and what each choice gives up.

## A state acts as its value

**Decision:** a `State<T>` reads as a `const T&` and is written with `=`, `+=`, `-=`, `++` and
`--`. The words `value()`, `set()`, `update()` and `copy()` do the same where a word is clearer.

**Why**

- `count = count + 1` reads as normal C++, and needs no new word.
- Reading makes no copy. A copy of a large value is slow, so it has its own word, `copy()`.
- `value()` is the only word for looking at the value. `count.get()`, `*count` and `count->get()` do
  not compile.
- `value()` and not `get()`: `get()` makes a state look like a `std::unique_ptr`, which it is not.

**What it gives up**

- `auto now = count;` is a second handle to the same state, not its value.
- A line such as `count += 1` does not show that it redraws a part of the screen.
- A reference to the value is good only until the next write.

**Not chosen**

- Only words, as in `count.set(count.value() + 1)`: it shows that `count` is a state, but hides
  a simple sum.

## A name in the theme says what kind of value it is

**Decision:** the fonts of a `Theme` are `titleFont`, `bodyFont`, `labelFont` and `captionFont`.

**Why**

- `currentTheme().title` reads as the title of the theme or of the app, so as a string.
- The value is a `Font`: a family, a size and a weight.

**What it gives up**

- The names are longer. The font and the color of a text are given apart.

**Not chosen**

- `titleStyle`: it suggests that the color is in it too, but a theme has its text colors apart.
- `textStyle.title`: one more level to read, and `title` alone still says nothing.

## A state that other threads write is read with copy()

**Decision:** a `CrossThreadState<T>` is read only with `copy()`, and does not turn into its value
by itself. `=`, `+=`, `-=`, `++`, `--` and `update()` change it, each in one step.

**Why**

- Another thread may write the value at any moment, so a reference to it would not be safe.
- `copy()` says in the code what the read costs: a lock and a copy.
- `total = total + 1` loses a step when two threads do it at once. It does not compile, and
  the error says to write `total += 1`, which locks inside.
- The operators are those of `std::atomic`, and return the new value: `const int id = ++next;`.
  Text and other types that are not cheap to copy return nothing.
- `update()` takes a lambda, and is only for a part of a larger value.

**What it gives up**

- `if (paused.copy())` is longer than `if (paused)`.
- `total += 1` and `total = total + 1` look alike, and only one compiles.
- A large value is copied for each read. A `CrossThreadState<std::shared_ptr<const T>>` avoids it.

**Not chosen**

- `auto lines = log.lock(); lines->push_back(line);`: a `lines` that lives too long stops the window.

## A function that builds a part of the UI is a section

**Decision:** a function that returns an `Element` is called a section, in the docs, in error
messages and in the API: `Section(fn, args...)` places one that takes arguments.

**Why**

- It is what you say when you point at the screen: "look at this section", "this section is
  broken". `Column(Section(Thermometer, celsius))` reads like what is shown.
- One idea has one word. "Kept as long as the section is on the screen" is clear only when it
  is clear what a section is.
- "Widget" stays the word for what Miune provides, such as `Button` and `Slider`.

**What it gives up**

- In other UI tools a section is a visible group with a heading. A `Section` here draws nothing
  of its own, and a visible titled group needs another name, such as `Panel`.
- A single button or a whole screen is a section too, which is a wide use of the word.

**Not chosen**

- Component: the usual word in UI frameworks, but very generic. Many projects use it for a
  part of the logic, not of the UI.
- Composable: a word from one framework, and an adjective.

## A thread for the UI belongs to a section

**Decision:** an app runs slow or endless functions with `startSectionThread(f)` or
`prepareSectionThread(f)`, not with a thread of its own. The section owns the thread. The function
publishes values, and the UI thread takes each one over between two frames.

The names say what it costs and how long it lasts: a thread starts, and it is the section's.

**Why**

- `std::thread` in the place of `std::jthread` compiles, and ends the program when it is
  destroyed. An exception in either ends the program too.
- Only the UI thread changes the value that the screen shows, so `value()` can look at it
  without a copy or a lock, also in a button's action.

**What it gives up**

- `publish(value)` copies the value for each call, also when no frame shows it.
- The UI thread waits for the function when the section leaves the screen. One that never
  asks whether to return holds up the window. After 100 ms the error handler is told.
- Input that changes while the thread runs, such as a pause button, still needs a
  `CrossThreadState`.

**Not chosen**

- `runInBackground` and `backgroundJob`: they hide that a thread starts.
- `threadWhileShown`: it sounds as if a minimized window ends the thread. It does not.
- `startThreadOnce`: "once" does not say when the thread ends.
- A plain `start()`: it stands in a button's action, far from the line that prepares the thread.
- Coroutines, for now: a dangling capture in one compiles. They could come later on top of this.
- `std::execution`: it is C++26, and Miune is C++23.

## A section thread that shows nothing takes WorkerThread<>

**Decision:** every section thread runs a function that takes a `WorkerThread`. `WorkerThread<>` has
no `publish()`, and its `SectionThread<>` no `value()`. `stopToken()` hands out the `std::stop_token`.

```cpp
startSectionThread([&engine](WorkerThread<>& worker) { engine.run(worker.stopToken()); });
```

**Why**

- A type that says "no value" makes `publish()` and `value()` fail to compile.
- What waits on a condition of its own ends at once, without waking up to look.
- `Engine::run(std::stop_token)` uses only the standard library, so it runs in a program without a UI.
- `WorkerThread<T>` is a `WorkerThread<>`, so one helper function serves both.

**What it gives up**

- A `std::stop_callback` on the token runs on the UI thread.
- Leaving out the result of a `startSectionThread` that shows nothing gives no warning.

**Not chosen**

- A function that takes `std::stop_token` in place of the worker: a second form to learn, and it has
  no `waitFor()`.
- A conversion of the worker to `std::stop_token`: `engine.run(worker)` hides what is passed on.

## A coroutine runs on the UI thread, a section thread on its own

**Decision:** `startSectionCoroutine` for what waits, `startSectionThread` for what works. Both end with
their section.

```cpp
SectionCoroutine Blink(State<bool> on) {
    while (true) {
        co_await delay(500);
        on = !on;
    }
}

startSectionCoroutine(Blink, on);                   // a lamp that blinks
const auto reading = startSectionThread(Measure);   // reads a slow sensor
```

**Why**

- An animation or a short delay needs no thread, and writes a `State` directly. Fifty blinking lamps
  are not fifty threads.
- Slow work in a coroutine holds up the window. The names say which of the two it is.

**What it gives up**

- Two tools for something that looks alike.
- Slow work in a coroutine compiles.

**Not chosen**

- `LaunchedEffect`, the name in Jetpack Compose: it does not say what it is or where it runs.
- `startSectionTask`: a task often means another thread. `startSectionTimer`: wrong for each frame.
  `animateSection`: wrong for a message that goes away after a second.

## A coroutine starts again when an argument changes

**Decision:** `startSectionCoroutine(fn, args...)` takes a function and its arguments, as `Section`
does. There is no separate key.

```cpp
SectionCoroutine ShowForAMoment(int item, State<int> shown);

startSectionCoroutine(ShowForAMoment, selected, shown);   // again for each new selected
```

**Why**

- A key repeated what the function used anyway, and one that was left out gave a coroutine that
  went on with an old value.
- The parameter says what counts: an `int` is the value, a `State<int>` is the state itself, which
  the coroutine may write without starting itself again.
- As `watch`, it does not compile in a function that returns no `Element`: such a helper, called
  twice in one section, would mix up two coroutines.

**What it gives up**

- What a lambda captures does not start it again. Only its arguments do.
- Each argument needs `==`.

## What a section keeps is named by what happens to it

**Decision:** `watch(value)` redraws on a change, `keep<Engine>()` only keeps an object, and
`keepResultOf(load)` keeps what a function returned. What several threads write is a `CrossThreadState`.

**Why**

- "Keep" is what a section does until it leaves the screen. "Store" sounds like a file or a
  database that is still there later.
- "Shared" does not say between whom: a copy of a plain `State` is shared too. "Cross thread" says when
  to use it.

**What it gives up**

- `CrossThreadState` is long.
- `keepResultOf` gives a small handle, read with `value()`, and not a `const T&`. With a reference,
  `const auto items = keepResultOf(load)` and a lambda that captures `items` would each copy
  the whole result on every redraw, without a word.

## What a section keeps belongs to its place in the code

```cpp
if (showDepth) {
    const auto depth = watch(12);
    text = std::format("Depth {} m, ", depth);
}
const auto speed = watch(5);   // stays 5
```

A section finds what `watch`, `keep`, `startSectionCoroutine` and the like keep by the file, the
line and the column of the call. What a run does not reach is destroyed after it.

```cpp
int Boost() { return watch(0); }       // does not compile: Boost returns no Element

Column(Gauge(speed), Gauge(depth));    // an error at run time: one watch, twice in one run
Column(Section(Gauge, speed), Section(Gauge, depth));   // right
```

**Why**

- Found by the order of the calls, `depth` took the value of `speed`. An `if` is plain C++, so
  it should do what it says.
- An `if` around `watch` then acts as `If` around a section: what is inside goes when it turns
  off, a thread too.

**What it gives up**

- A value in an `if` starts again when the `if` turns on. To keep it, watch it above the `if`.
- A `watch` in a loop is an error. Use `ForEach` with a key.
- A helper cannot make a state and return it. The function that returns the `Element` watches it.
- The check reads the function's name as the compiler writes it, from
  `std::source_location`. A lambda does not tell what it returns, so it compiles there.

**Not chosen**

- The rule of React's hooks, never in an `if`, with an error at run time: it asks the reader to
  know how the library finds things.
- To tell two calls of a function apart by their order: when one of them is in an `if`, the
  other takes its value.
- A name for each `watch`: a name has to be kept in step by hand.

## A function and its arguments stand side by side

```cpp
Section(ShipCard, ship)
Tab(Page::map, "Map", MapView, ships, selected)
SidePanel(open, {.title = "Settings"}, SettingsForm, units)
startSectionCoroutine(ShowForAMoment, item, shown)     // again for another item
const auto chart = keepResultOf(loadChart, file);      // again for another file
```

**Why**

- An app needs no `std::bind_front` and no lambda only to pass something on.
- With `keepResultOf([file] { return loadChart(file); })`, the chart of the old file stays on the
  screen when `file` changes. As an argument it is compared, as for a coroutine.
- An argument that did not change is compared without a copy.

**What it gives up**

- `keepResultOf` takes four arguments at most: C++ allows no place of the call after any number
  of arguments. More go in a struct.
- A large argument of `keepResultOf` is compared on every redraw. The result of another
  `keepResultOf` is compared by its handle, in no time.
- `keepResultOf` does not take a function of a `State<T>`: it would not see when the value
  changes. Its parameter is the value.

**Not chosen**

- `Tab(Page::map, "Map", MapView(ships, selected))`: C++ builds the map also while another tab is
  open.
- `keepResultOf` that ignores a changed argument: a picture of old data, without an error.

## If takes ready elements and sections

**Decision:** `If(open, Text("Open"))` and `If(open, Details)` both work. `If` only shows or hides. A
value that may be missing gets a plain `if` in its section.

**Why**

- It reads like the screen, without a lambda.
- `watch` works in an `if`, so a section can return early: `if (!ship.value()) return Text("No ship");`.

**What it gives up**

- C++ computes the arguments of a call first. `If(ship.value().has_value(), Text("{}",
  ship.value()->name))` compiles, and reads a name that is not there. A standard library with its
  checks on, such as GCC's with `-D_GLIBCXX_ASSERTIONS`, stops there with a message.
- A ready element is built also when it is hidden.

**Not chosen**

- Only functions, `If(open, [] { return Text("Open"); })`: it is safe, but the lambdas hide what is
  on the screen.
- `If(ship, ShipCard)`, which hands the value of a `std::optional` to the section: one type would work
  in another way than every other condition.

## A section gets copies of its arguments

**Decision:** `Section(fn, args...)` copies `args`, and does not compile when `fn` takes a `T&`.

**Why**

- A section can redraw later without its parent, when the variables of the parent are gone.
- A change through a `T&` would go to the copy and be lost without a word.

**What it gives up**

- A large argument is copied each time the parent redraws. A `State` or a `std::shared_ptr` is cheap
  to copy.
- `std::ref(x)` still passes a reference. `x` must then live as long as the section.

## There is no global state

```cpp
Element MainScreen() {
    const auto page = watch(Page::map);
    return Column(Section(Menu, page), Section(Content, page));
}
```

State for the whole app lives in the top section, which passes it down.

**Why**

- The arguments of a section show what it uses, and the state lives as long as the section that
  made it. A global has neither.
- The store with string names wrote each name twice, and a typo made a second state.

**What it gives up**

- A section deep inside gets the state only when it is passed down. When the sections between
  do not use it, pass them the finished element instead: `Sidebar(Section(SpeedLabel, units))`.
- C++ cannot forbid a global `State<T>`. Only `watch` for a global is an error.

**Not chosen**

- `mutableStateOf(value)`: a second way to make a state. `main()` and tests write the type,
  `State<int> count{0}`.
- A value that is provided at the top and found by its type below: it hides what a section
  needs, and a missing one shows only at run time. It may come if an app needs it.

## A list says what identifies a row

```cpp
ForEach(ships, keyedBy(&Ship::id), ShipRow)
```

**Why**

- Without a key, a removed ship gave its state to the next row, without an error.
- `keyedBy` says what the member is for. The key can be any field, so Miune asks nothing of the
  struct.
- The list names the key once, and without it the code does not compile.

**What it gives up**

- Every list needs a key, also one whose rows keep nothing.
- Two items with the same key are an error only at run time.
- A row redraws on its own, so its lambda may not capture by reference. That still compiles.

**Not chosen**

- A plain `for` loop that pushes sections into a vector: it says how the list is built, not what
  is on the screen, and a forgotten key would compile. Choose the items first, with standard
  ranges, and put an `if` about one item into its row.
- `Column` with a function that adds its children: it reads as steps too.
- A coroutine that yields the rows: a parameter taken by reference can dangle.
- Comparing the items: "renamed" and "replaced by another one" look the same.
- A member that must be called `id`, or a concept for it: a struct may have another name for
  it, or none.
- Rows, sections and actions that may capture nothing, and get what they need as arguments: it
  would stop a dangling `[&]`, but also a safe `[units]`, and short lambdas would get long. C++
  users know what `[&]` does.
- `ForEach(ships, &Ship::id, ShipRow)`: it does not say what the member is for.

## A text wraps where its width is limited

```cpp
Text(description)                                          // as many lines as it takes
Row(Text(file.name, {.maxLines = 1}, Modifier{}.weight(1)),    // one line, then "…"
    Text(file.size))
Row(Icon(), Text(longText), Button("Open"))                // the text wraps, the button stays
```

**Why**

- A text that runs over what is beside it is never what an app wants.
- `maxLines` covers one line and a short preview with one word.
- Miune finds the lines itself, so they follow the same rules on Windows and Linux.

**What it gives up**

- A text that wraps changes the height of its row. `{.maxLines = 1}` keeps one line.
- A full `Row` measures the children that give way twice.
- Chinese and Japanese break between any two characters.

**Not chosen**

- A `Row` that shrinks each child by the same part, as in CSS: the short size of a file would
  wrap as well as its long name.
- A `Row` that offers each child what the ones before it left, as in Compose: a long text first in
  the row takes all of it, and the button after it is gone.
- `Text(text, font, color)` next to `Text(text, {.font = ..., .color = ...})`: two ways to say the
  same.
- `{.wrap = true}`: the default would stay the broken one.
- `TextOverflow::Ellipsis`: a preview of two lines needs a count as well.
- The line breaking of DirectWrite, and a Unicode library on Linux: two sets of rules, and one more
  library.

## One order for the arguments of an element

```cpp
// what it shows, options, Modifier, children
Text(name, {.maxLines = 1}, Modifier{}.weight(1))
Column(Modifier{}.padding(16), Text("Name"), TextField(name))
SidePanel(open, {.title = "Settings"}, Modifier{}, SettingsForm)
DrawArea(Modifier{}.height(120), drawChart)      // what fills it goes last, as children do
```

**Why**

- A text or a button reads best with its label first; its place on the screen is a detail.
- A `Column` or a `Row` is its layout. After twenty lines of children nobody finds it.
- Options and `Modifier` can each be left out.

**What it gives up**

- The `Modifier` is last on some elements and first on others. An element with children is easy to
  tell from one without.

**Not chosen**

- Any position: a `Modifier` between two children reads like one of them, and `{.spacing = 12}`
  needs a fixed place to compile.
- The `Modifier` always first: `Text(Modifier{}.weight(1), "Name")` hides the text.
- Colors as arguments, `Button("Reset", m, red)`: `ButtonStyle::Danger` says what the color is for.

## The spacing is an option of the container

```cpp
Column({.spacing = 12}, Modifier{}.padding(16), Text("Name"), TextField(name))
```

**Why**

- The gap is written once, and an `If` that shows nothing leaves none.
- The options come before the `Modifier`, as in `Grid` and `Button`.

**What it gives up**

- `Column({}, ...)` does not compile, as `{}` could be the options or the `Modifier`.

**Not chosen**

- `Modifier{}.spacing(8)`: it would also compile on a `Button`, and do nothing.

## A dialog is a part of the screen, shown while a state is true

```cpp
Button("Delete route...", [asking] { asking = true; }),
Dialog(asking,
       {.title = "Delete the route?"},
       Text("It has 14 waypoints. This can't be undone."),
       DialogButton("Cancel"),
       DialogButton("Delete", deleteRoute, ButtonStyle::Danger))
```

**Why**

- The code shows what can be on the screen, as for everything else.
- Every `DialogButton` closes the dialog, so none can forget to. A dialog without one does not compile.
- Enter presses the primary button and never a `Danger` one, so nothing is deleted by accident.
- It takes no room where it stands: no `spacing` around it and no cell of a `Grid`.

**What it gives up**

- The question and what happens after the answer are apart from the click that asks.

**Not chosen**

- `if (co_await ask("Delete?"))`: short for a yes or no, but it does not fit a form.
- A window of the desktop: it could leave the app's window, but needs code for each platform.

## A split keeps the size of each pane in a state of the app

```cpp
SplitRow(Pane(listWidth, {.min = 120}, FileList),
         Pane(Editor))
```

**Why**

- The size is written once. The app can save it, and start with it.
- One pane has no size and takes the rest, so the panes always fill the window. No such pane, or
  two, does not compile.
- Only the user changes the state. In a small window the panes shrink, and come back as they were.

**What it gives up**

- The pane that takes the rest can't be hidden: the others would leave a hole.
- A hidden pane forgets what its content keeps, such as a scroll position, as with `If`. Its size
  is in the state of the app, so it stays.
- Two equal halves don't stay equal when the window grows.

**Not chosen**

- `Divider(listWidth)` between two children of a `Row`: the width is written twice, also in
  `Modifier{}.width(listWidth)`, and nothing checks that both are the same.
- A share from 0 to 1: a list at the side would grow with the window.
- `If(logShown, Pane(...))`: an `If` is an element, and the check that one pane takes the rest
  needs to know the panes. `shown` is a `bool`, as in `Column(..., If(logShown, Log))`.
- `.resizable` on `SidePanel`: no divider between a plot and a table.

## A scrollbar stands beside the content

**Why**

- A scrollbar over the content covers what stands at the end of a row, such as a number.
- No app has to know how wide a scrollbar is, or whether there is one.

**What it gives up**

- The content gets narrower when it starts to overflow, so its texts may wrap in other places.
- Content that overflows is measured twice, the first time only until it does.

**Not chosen**

- Room for a scrollbar at all times: a gap with no reason while everything fits.
- A scrollbar over the content that fades out: it still covers the content in use.

## A table shows the app's own objects, a field in each column

```cpp
Table(opened, recordings, keyedBy(&Recording::id),
      TableColumn("Name", &Recording::name),
      TableColumn("Quality", &Recording::quality, qualityName),
      TableColumn("Length (min)", &Recording::minutes, {.decimals = 1}))
```

**Why**

- A column refers to the field itself. An index or a string id would repeat its name.
- The table sorts by the value: 3.5 comes before 12.4, which it does not as text.
- The selection is the id of the row, so it stays with its row when the order changes.
- `keyedBy` says what the id is for, as in `ForEach`.
- `styledBy(stateStyle)` takes the value or the whole row. `{.style = stateStyle}` would not
  compile: C++ does not find the type of a function in braces.
- `styledBy` before the columns is for the whole row, with a `RowStyle` of its own: a row has no
  text to put a frame around.
- Every second row is an option of the table. A function of the row can't do it: the place of a
  row changes with the order.
- A narrow table cuts titles and text before numbers: a number that is cut reads as another one.
- A field of another struct, a fraction without its decimals or an `enum` without its text does
  not compile.

**What it gives up**

- Cells are text only: no icon or button in a row. It is also why 10,000 rows are fast.
- The table keeps the order itself. The app can't read it, or start with one.
- The text of every row is made each time the section redraws.

**Not chosen**

- Cells as elements: each would be a node, and sorting would need a second function for the value.
- The order in a `State` of the app: one more line for every table, which few apps need.
- Only text, as `Table({{"Name"}, ...}, rows)`: it stays for a few fixed rows, and can't sort.

## A menu is a list of items, with each shortcut in its item

```cpp
MenuButton("Route",
           {MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S, .enabled = changed}),
            MenuItem("Show grid", gridShown),
            MenuDivider(),
            MenuItem("Delete...", askDelete)})
Text(route.name, Modifier{}.contextMenu({MenuItem("Rename...", rename)}))
MenuBar(Menu("File", {MenuItem("Save", save)}), Menu("View", {MenuItem("Show grid", gridShown)}))
```

**Why**

- The shortcut is written once: the menu shows it, and it works while the menu is closed.
- `MenuItem("Show grid", gridShown)` takes the state, so the check mark can't differ from it.
- `Mods::Ctrl + Key::S` is checked by the compiler, a string `"Ctrl+S"` is not.
- The same list serves a `MenuButton`, a right click and a `Menu` of a `MenuBar`.

**What it gives up**

- Two items with the same shortcut compile, and the first element that takes the key wins.
- The items are made each time the section redraws, also while the menu is closed.
- No menu inside of a menu, and no icons.

**Not chosen**

- Any `Element` as an item: a menu could hold a slider, but each app would draw its own lines,
  shortcuts and check marks.
- A `Row` of `MenuButton`s as the menu bar: it looks like drop-down buttons, a click takes the
  focus out of the text, and an open menu can't follow the pointer to the next one. `MenuBar` does.
- The menu of the desktop: it looks at home, but needs code for each platform, and Wayland has none.
- `Dropdown` for actions: it chooses a value, and shows the chosen one.

## A slider says how far apart its stops are

```cpp
Slider(speed, {.min = 0.5, .max = 4, .step = 0.5})    // stops at 0.5, 1, ... 4
Slider(engine.power(), [](double power) { send(SetPower{power}); }, {.max = 100})
```

**Why**

- `.step = 0.5` is what the app wants. The number of stops had to be worked out, and changed with the range.
- The names of a `NumberField`, and a `State<double>` as there, so one value can have both.

**What it gives up**

- When the range is no whole number of steps, the last step is shorter: `{.max = 10, .step = 3}` stops at
  0, 3, 6, 9 and 10. Nothing reports it.

**Not chosen**

- The number of stops between the ends, as in Compose: `.steps = 6` reads as six stops, and makes eight.
- A `State<int>`: the step would have to be a whole number, and nothing at compile time can check that.

## A switch flips its own state

```cpp
Switch(dark)                                                    // a click or Space flips it
Switch(engine.running(), [](bool on) { send(RunEngine{on}); })  // a value the app keeps
Switch(engine.running())                                        // does not compile
```

**Why**

- `Switch(dark)` is what everyone writes first, so it does what it says. The state is named once.
- The same forms as `Checkbox`.

**What it gives up**

- A switch that only shows a value needs `{.enabled = false}` and a function that does nothing.

**Not chosen**

- `Switch(dark, Modifier{}.clickable(flip))`: without the `clickable` it compiles and does nothing.
- A label in the switch: it stands at the other end of a row, away from its text. A `Checkbox` has one.

## A series takes the state that shows it

```cpp
LinePlot({{.label = "Rudder", .points = rudder, .visible = showRudder},     // a click on "Rudder" flips it
          {.label = "Heading", .points = heading}})                         // always shown
```

**Why**

- The state stands in its series. A list of flags beside the series had to keep the same order.
- The same `showRudder` can drive a `Checkbox` or a `MenuItem`.
- `.visible` still takes a `bool`, for a series that the app alone hides.

**What it gives up**

- Two series with the same state are switched together. The compiler can't tell if that is meant.

**Not chosen**

- `.onToggle` with the index of the series: move a series, and the wrong line hides.
- Every entry can be clicked, with the state kept in the plot: the app could not read it or save it.

## A window has options of its own

```cpp
App({.title = "Demo", .width = 860, .height = 1140, .backend = backend}, MainScreen).run();
```

**Why**

- `App(Modifier{}.padding(16), MainScreen)` and `Text("Hello", Modifier{}.title("Demo"))` compiled and
  did nothing. Neither compiles now.
- All settings are in one struct, as with `Button` and `Slider`. Before, `onError` was only in `AppConfig`.

**What it gives up**

- The width and the height are those of the content at the start. The window is a little larger, as the
  title bar and the borders come on top.

**Not chosen**

- The settings on a `Modifier`: it styles an element, and a window is none.
- The screen as an option, `{.root = ...}`: a window without one compiles.

## A test sees what a window would leave out

```cpp
test::Scene scene(elementRoot(Demo));
scene.click(780, 253);     // the bonus row goes away, and the cards below it move up
scene.frame();
scene.errors;              // "the window would show an old picture at (24, 344), 812 x 62: ..."
```

**Why**

- A window draws only what changed. What Miune forgets there shows on the screen and in no test:
  a test had to ask about each element by name.
- `Scene` compares the drawing calls of two frames, so every test looks for it, also those of apps.
- It finds a mistake of the app too: a drawing that reads a value that is no `State`.

**What it gives up**

- Only what a `Scene` clicks is checked. Text is taken to be as large as it was measured.

**Not chosen**

- Draw everything every frame: right by itself, and slow for a map or a long table.
- Compare pixels: slower, needs a graphics driver, and says neither what is old nor why.

## Controls are equally tall

```cpp
Row(TextField(name, Modifier{}.weight(1)), Button("Add", add));   // line up with no sizes given
```

**Why**

- A field and its button stand side by side in every form, and a different height looks like a mistake.
- The height is a line of the theme's `bodyFont` with 6 above and below, whatever font the control has.

**What it gives up**

- A `Checkbox`, a `Switch` and a `Slider` keep their own height: they have no box to line up.

**Not chosen**

- Stretch a `Row` to its tallest child: it would stretch a text or a switch too.

## Every example is clicked through in a test

```cpp
int main() {   // tests/examples/demo_tests.cpp
    return clickThrough(elementRoot(MainScreen), {860, 1140}) == 0 ? 0 : 1;   // the real main.cpp
}
```

**Why**

- The demo was cut off by the window at every size, and nothing said so: its test ran a copy of an
  older demo, at one size, and looked only for crashes.
- A new example needs one such file, and gets the clicks, the keys and the window sizes.

**What it gives up**

- It finds what is broken anywhere: old pictures, errors, elements out of reach. It can't know what
  a button should do; that needs a test of its own.

## The focus ring is for the keyboard

```cpp
Box(Modifier{}.clickable(open), Text("Kitchen"));   // Tab goes to it, scrolls to it and shows a ring
LazyColumn(1000, 32, Row);                          // one Tab stop; the arrows go through the items
```

**Why**

- A person who uses the keyboard has to see where it is, on everything that can be clicked. An app
  does nothing for it.
- After a click the pointer shows where one is. A ring there would stay behind on every card.
- A list of 1000 items with a stop for each is a list that `Tab` never leaves.

**What it gives up**

- The items of a `Column` or `ScrollColumn` are a stop each: Miune can't tell a list from a form.
- A `LazyColumn` whose focused item is scrolled away with the wheel loses the focus.

**Not chosen**

- A ring outside of every element: a list item that fills its list has no room for it.
- A switch to turn the ring off, or a number for the order of `Tab`: the first makes an app of no
  use without a mouse, the second repeats the order of the code.

## A disabled element keeps the click

```cpp
Column(Modifier{}.clickable(openShip),                       // a card
       Button("Delete", remove, {.enabled = canDelete}))     // disabled: a click on it opens nothing
```

**Why**

- `{.enabled = false}` says that clicks do nothing. A click that opens the card behind the button does something.
- Browsers do the same.

**Not chosen**

- The click goes on to the card: a button that is disabled just as it is clicked would open the card.

## A test uses every element at random

```cpp
RandomUser(seed).use(300);   // 300 clicks, keys, wheel turns and window sizes; the seed gives the same ones again
```

**Why**

- It does what nobody writes a test for, such as `Tab` in a dialog while the window is 40 high.
- `Scene` tells after each step whether the window would show an old picture, or an error came up.
- A mistake it finds has a seed and a step, so it can be looked at again.

**What it gives up**

- Like the click-through tests, it can't know what a button should do.
- A new element is only used once it is in `tests/examples/every_element.hpp`.

**Not chosen**

- Another seed on every run: a pull request would fail for a mistake that is not its own.
- A fuzzer such as libFuzzer: it needs Clang, and a test here runs on each compiler.

## The wheel goes on to the page

```cpp
ScrollColumn(Modifier{}.fillMaxHeight(),                             // the page
             LazyColumn(200, 22, Modifier{}.height(200), LogLine))   // at its end, the wheel scrolls the page
```

**Why**

- A list in the middle of a page stopped the wheel there, also one too short to scroll at all.
- Browsers do the same.

**What it gives up**

- A long turn of the wheel in the list goes over into the page without a stop.

**Not chosen**

- An option on the list: nobody looks for one until the page is stuck.
- The page behind a panel that only lies over it: the wheel there is meant for the panel.

## The clipboard is two functions

```cpp
Button("Copy position", [position] { copyToClipboard(position); })

const std::string pasted = clipboardText();
```

**Why**

- An action of a button is a plain function, with no `App` in its hands.
- The names say where the text goes and that it may be read by other programs.
- A test without a window has a clipboard in memory. It neither reads nor changes what the user copied.

**What it gives up**

- Only the UI thread may call them; another thread gets a `std::logic_error`. Windows and Wayland tie the
  clipboard to a window, which lives on that thread.
- On Wayland the copied text goes away with the program, unless the desktop keeps it.
- Text only, no pictures or files.

**Not chosen**

- `app.clipboard()`: every section with a copy button would need the `App`.
- `clipboard().set(text)`: it reads as a value of the app, not as something that all programs share.

## A value moves to where it should be

```cpp
const auto width = animateTo(open ? 260 : 0, 150ms);
Box(Modifier{}.width(width.value()), ...)
```

**Why**

- The section says where the value should be, and not how it gets there. A change on the way, or a
  section that leaves the screen, needs no code.
- `150ms` and not `150`: a number without a unit does not compile.
- When the value has arrived there is no frame and no timer.

**What it gives up**

- The section that reads the value runs on every frame of the move. Pass it on to a small section.
- Nothing moves as an element appears for the first time or leaves the screen.

**Not chosen**

- `Modifier{}.animate(150ms)`, which moves whatever changed on an element: nobody sees what will move.
- Springs in place of a duration: they have no fixed end, which makes tests harder.

## The window has the theme

```cpp
App({.title = "Demo", .theme = NightRed()}, MainScreen).run();
Dropdown(windowTheme(), Option(Theme::System(), "As the system"), Option(NightRed(), "Night, red"))
```

**Why**

- A theme is a function that returns a value, as a screen is a function that returns an element. An
  app adds one without a word to Miune.
- Nobody wraps the app to give it colors. The window behind the content and its title bar get them too.
- A finished element, such as `Text("Hello")`, can't have the colors of another theme than the one it
  is shown in.
- `Theme::System()` is a pair of themes and not a `Theme`, so `Theme::System().text` does not compile:
  it has no one color.

**What it gives up**

- Another theme for a part of the window. Such a part sets its own colors.
- An app that sets no theme turns dark where the system is dark. One with fixed colors needs
  `.theme = Theme::Light()`.

**Not chosen**

- `WithTheme(theme, sections...)` around a part of the tree: it left the window behind it in the light
  color, and a finished element inside kept the colors from outside.
- A `darkMode` switch: an app may want more than two themes.
- An `enum` of themes with a table of colors: each theme would be written twice.
