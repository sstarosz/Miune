# Examples

Each example is one `main.cpp`: the UI and the window host together, so you can
read it top to bottom and copy it into an app. They need the Win32 host. Build
them with `cmake --build --preset default` and run them from
`build\examples\Release\`. Add `--vulkan` to draw with Vulkan instead of Direct2D.

## Demo

[`demo/main.cpp`](demo/main.cpp) · `miune_demo`

A counter, a toggle with conditional content, text fields, a slider, an animated
progress bar and a long selectable list. Every card is its own composable, so a
click recomposes only that card. Animation and periodic work run as
`LaunchedEffect` coroutines inside the composition.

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
through a `SharedState`. A `LinePlot` shows the newest seconds. The button runs
a slow job on another thread, which reports back the same way.

![The live data example](../docs/images/examples/example-live.png)

## Pictures

The pictures are drawn with no window by `miune_screenshots`, which includes the
examples without their hosts:

```bat
build\examples\Release\miune_screenshots.exe --out docs\images\examples --scale 1 --only example-demo
```
