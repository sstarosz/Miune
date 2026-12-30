# Examples

Each example is one `main.cpp`: the UI and the window host together, so you can
read it top to bottom and copy it into an app. They run on
Windows and on Linux with Wayland.

- **Windows:** build them with `cmake --build --preset default` and run them from
  `build\examples\Release\`. Add `--direct2d` to draw with Direct2D instead of Vulkan.
- **Linux:** build them with `cmake --build --preset linux` and run them from
  `build-linux/examples/`.

## Demo

[`demo/main.cpp`](demo/main.cpp) · `miune_demo`

A counter, a toggle with conditional content, a shopping list, text fields, a slider, an
animated progress bar and a long selectable list, in a window that scrolls. Every card is its own section, so a
click recomposes only that card. Animation and periodic work run as
section coroutines inside the composition.

![The demo](../docs/images/examples/example-demo.png)

## Drawing

[`drawing/main.cpp`](drawing/main.cpp) · `miune_drawing_demo`

Custom drawing with `DrawArea`: an endless grid, a curve and a mesh island
through a view that you pan and zoom. An arrow flies along the curve and can be
dragged.

![The drawing example](../docs/images/examples/example-drawing.png)

## Live data

[`live/main.cpp`](live/main.cpp) · `miune_live_demo`

A worker thread measures a signal a thousand times a second and publishes it
through a `CrossThreadState`. A `LinePlot` shows the newest seconds. The button runs
a slow job on another thread, which reports back the same way.

![The live data example](../docs/images/examples/example-live.png)

## Menus

[`menus/main.cpp`](menus/main.cpp) · `miune_menus_demo`

A small notepad with a menu bar. The shortcuts in the menus work while they are
closed, items have check marks or are dimmed, and a right click on the page
opens a menu of its own.

![The menus example](../docs/images/examples/example-menus.png)

## Split

[`split/main.cpp`](split/main.cpp) · `miune_split_demo`

Notes in three panes: the list, the note and its numbers. The dividers between
them are dragged with the mouse, or moved with Tab and the arrow keys. The menu
View hides the list and the numbers.

![The split example](../docs/images/examples/example-split.png)

## Table

[`table/main.cpp`](table/main.cpp) · `miune_table_demo`

A table of the app's own objects. A click on a header sorts, a click on a row or
the arrow keys select one, and the rows scroll below the header.

![The table example](../docs/images/examples/example-table.png)

## Pictures

Each example draws its own picture, with no window:

```bat
build\examples\Release\miune_demo.exe --screenshot docs\images\examples\example-demo.png
```
