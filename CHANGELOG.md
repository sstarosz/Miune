# Changelog

All notable changes to Miune are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
While the version is 0.x, a minor release may break the API.

## [Unreleased]

### Added

- **Custom drawing:** `DrawArea(Modifier, onDraw)`, an element the app draws
  itself through a `DrawScope` with local coordinates, clipped to the element.
  States and the theme read in `onDraw` repaint it when they change.
- `miune_drawing_demo`, an example plot drawn with `DrawArea`.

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
