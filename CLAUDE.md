# Miune

Miune is a generic C++23 UI library: a header-only core (`include/miune/core`,
namespace `miune`, inline namespace `v1`) with a window and a Direct2D canvas for Windows
(`src/backend/win32`), a Wayland window for Linux (`src/backend/wayland`) and a Vulkan canvas (`src/backend/vulkan`), the default.

## What belongs here

- **Generic tools only.** Miune provides elements, layout, drawing and input
  that any app could use. Nothing specific to one app goes in. When an app
  finds a tool missing or too hard to use, improve the tool in Miune. Leave the
  app's own screens and logic in the app.
- **An API you can read like the screen.** Code that uses Miune should let a
  reader picture the UI. Prefer typed values (an `enum class`, a struct) over
  indexes and magic numbers. Prefer plain structs over builder objects. Never
  make the caller write the same thing twice, such as a title in one list and
  its view in another. Example:

  ```cpp
  return Tabs(page,
              Tab(Page::map, "Map", MapView),
              Tab(Page::dynamics, "Dynamics", DynamicsView));
  ```

- **Never write a name twice.** Refer to a thing by the object itself, not by a
  string or an index that repeats its name. A string id or a position has to
  be kept in step by hand, and a typo in it shows up only at run time, if at
  all. A band between two plot series takes the series:

  ```cpp
  LinePlot({trial, model}, m, {.bands = {{.from = model, .to = trial}}});   // not {.from = "model"}
  ```

- **Check at compile time.** Shape the API so that a mistake does not compile:
  typed values, `enum class`, concepts and `requires` on templates, and
  `static_assert` for what must hold. A check at run time is the last resort.
- **`constexpr` where possible.** Make constants `constexpr`, and functions and
  constructors too, wherever they can be. Prefer them over macros and
  run-time setup.
- **Breaking changes are fine.** The library is pre-release (`0.x`, `-dev` on
  main). Prefer a clean API over keeping an old one.

## Building and testing (Windows)

From PowerShell, set up the MSVC environment, then use the presets:

```powershell
& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -SkipAutomaticLocation
cmake --preset default
cmake --build --preset default
ctest --preset default -E app_tests
```

- `app_tests` opens a real window. Leave it to CI and don't run it locally.
- `wayland_app_tests` opens its window on a compositor inside of the test, so nothing shows on
  the desktop. It is safe to run anywhere.
- On a Windows PC, GCC (the `linux` preset) runs only in CI. Check the Linux jobs on every PR.
- `asan` is the AddressSanitizer preset. CI runs it on Windows and Linux.

## Code style

- Format with clang-format: LLVM style, indent 4, column limit 100.
- Headers are `.hpp`. Private members use the `m_` prefix.
- Comments describe the code as it is now. Leave history and "changed from" notes
  to commits and PRs.
- No people's names in files.
- No `mutable` lambdas in the API, its examples and new code: they read like a
  workaround. A `State` is written through a const copy, so a lambda that
  captures one by value needs no `mutable`; keep other changing values in a
  `State` or outside the lambda. Only library internals that move a captured
  value out of the lambda may still need it.
- Use the standard library only. Never use a Google library.

## Tests

- Unit tests live in `tests/unit/<name>_tests.cpp` and use the repo's own
  `CHECK` runner, as the existing files do. Add new files to the `foreach` list
  in `tests/CMakeLists.txt`.
- Drive compositions with `test::Scene` (`miune/testing/recording_canvas.hpp`):
  it records draw calls, and you can click, move and advance time.
- For real pixels, use `OffscreenView` / `renderToBitmap`
  (`miune/backend/offscreen.hpp`). It draws into memory, with Direct2D on Windows
  and Vulkan on Linux, with no window.
- Every C++ example in `README.md` has a name (```` ```cpp tooltip ````) and is compiled
  by `tests/docs/readme_examples.cpp`. Add new ones there.
- Never take screenshots of the desktop and never control the user's computer.
  When you need to see how something looks, render it offscreen.

## Screenshots of new UI elements

A pull request that adds a UI element, or changes how one looks, includes
pictures of it in its description, so the reviewer can see what is being added.

1. Add or update a scene in `examples/screenshots/main.cpp` that shows the
   element as an app would use it. Include the state that matters, such as a
   hover or a selection, through the scene's `act`.
2. Build it and render the scene:

   ```powershell
   cmake --build --preset default --target miune_screenshots
   .\build\examples\Release\miune_screenshots.exe --out shots --only <scene>
   ```

3. Look at the picture yourself before you share it.
4. Push the pictures to the `pr-screenshots` branch, in a folder named after
   the PR (`pr-<number>/<scene>.png`). Embed them in the PR description with
   `https://raw.githubusercontent.com/sstarosz/Miune/pr-screenshots/pr-<number>/<scene>.png`.
   Keep the pictures out of `main`.

## Pull requests

- Note every gap or idea as a GitHub issue first.
- An issue that proposes an API or UI change shows **before and after**: the code an
  app writes today, then the code it would write after the change.
  Where the change is visible, add a picture of each (a mockup for the after).
- One small, single-purpose PR per issue, on a feature branch from the latest
  `main`, with `Fixes #<issue>` in the description.
- Update `README.md` and the `[Unreleased]` section of `CHANGELOG.md` with the
  change.
- Never merge a PR yourself unless the maintainer has said to merge it.
