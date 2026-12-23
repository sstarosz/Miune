# Using Miune from another project

Miune is a CMake package. Pick one of three ways to bring it in; all of them
give you the same targets:

| Target          | What it is                                                     |
|-----------------|----------------------------------------------------------------|
| `Miune::core`   | Header-only core and DSL, any platform. `#include <miune/miune.hpp>` |
| `Miune::app`    | What an app links, on every platform: `Miune::win32` on Windows, pictures without a window (`OffscreenView`) on Linux. |
| `Miune::win32`  | Win32 window host (`App`, Direct2D canvas). Windows only.       |
| `Miune::vulkan` | Vulkan canvas. On Linux it draws offscreen only. Present when Miune was built with the Vulkan SDK. |

Versioning: Miune follows SemVer. While it is 0.x, a minor bump (0.1 → 0.2) may
break the API, so `find_package(Miune 0.1)` only accepts 0.1.x. Pin the
version you build against. `main` always carries the next version with a
`-dev` marker (for example 0.2.0-dev in `MIUNE_VERSION_STRING`), and
`find_package(Miune 0.2)` accepts it, so an app can follow `main`.

## 1. Installed package (simplest)

```bat
cd path\to\miune
git checkout v0.1.0
cmake --preset default
cmake --build --preset default
cmake --install build --config Release --prefix C:\dev\miune-0.1.0
```

In your project:

```cmake
find_package(Miune 0.1 REQUIRED)            # or: COMPONENTS win32 vulkan
target_link_libraries(app PRIVATE Miune::win32)
```

Configure with `-DCMAKE_PREFIX_PATH=C:\dev\miune-0.1.0`. If the package was
built with Vulkan, the Vulkan SDK must be installed on the machine that builds
your project too (the package config finds it).

## 2. vcpkg overlay port (pinned, reproducible)

Put a port in your project, for example `ports/miune/`, that fetches Miune at a
fixed tag or commit with `vcpkg_from_git`, builds it with `vcpkg_cmake_configure`, and calls
`vcpkg_cmake_config_fixup(PACKAGE_NAME Miune CONFIG_PATH lib/cmake/Miune)`.
Then add `"miune"` to your `vcpkg.json` and point
`VCPKG_OVERLAY_PORTS` at `ports/`. `find_package(Miune 0.1 REQUIRED)` works the
same as above.

## 3. add_subdirectory / FetchContent (co-developing both)

```cmake
add_subdirectory(path/to/miune ${CMAKE_BINARY_DIR}/miune)
target_link_libraries(app PRIVATE Miune::win32)
```

When Miune is not the top-level project, its tests, examples and install rules
are off by default (`MIUNE_BUILD_TESTS`, `MIUNE_BUILD_EXAMPLES`,
`MIUNE_INSTALL`), and its warning flags do not leak into your targets.

## Options

| Option                 | Default                 | Meaning                          |
|------------------------|-------------------------|----------------------------------|
| `MIUNE_VULKAN`         | `ON`                    | Build `Miune::vulkan` if the SDK is found (Windows only) |
| `MIUNE_BUILD_TESTS`    | ON when top-level       | Build the test suite             |
| `MIUNE_BUILD_EXAMPLES` | ON when top-level       | Build the demo                   |
| `MIUNE_INSTALL`        | ON when top-level       | Generate install/export rules    |
