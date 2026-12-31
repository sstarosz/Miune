cmake_minimum_required(VERSION 3.21)
project(Miune
  VERSION 0.2.0
  DESCRIPTION "Compose-style declarative UI library for C++23"
  LANGUAGES CXX)

# Pre-release marker of the version string. main carries the next version with
# "-dev"; a release clears it, so a tag reads "0.2.0" and main "0.2.0-dev".
set(MIUNE_VERSION_PRERELEASE "dev")
if(MIUNE_VERSION_PRERELEASE)
  set(MIUNE_VERSION_STRING "${PROJECT_VERSION}-${MIUNE_VERSION_PRERELEASE}")
else()
  set(MIUNE_VERSION_STRING "${PROJECT_VERSION}")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# ---- options -----------------------------------------------------------------
# Tests and examples are only built when Miune is the top-level project, so a
# consumer pulling it in with add_subdirectory/FetchContent only gets the
# library targets.
option(MIUNE_BUILD_TESTS    "Build Miune's tests"    ${PROJECT_IS_TOP_LEVEL})
option(MIUNE_BUILD_EXAMPLES "Build Miune's examples" ${PROJECT_IS_TOP_LEVEL})
option(MIUNE_VULKAN         "Build the Vulkan canvas backend (needs the Vulkan SDK; on Linux text also needs fontconfig, FreeType and HarfBuzz, and a window the Wayland libraries, libdecor and xkbcommon)" ON)
option(MIUNE_INSTALL        "Generate install/export rules" ${PROJECT_IS_TOP_LEVEL})

include(MiuneWarnings)   # miune_warnings: build-only, never exported

# ---- generated version header -------------------------------------------------
configure_file(cmake/version.hpp.in
  ${PROJECT_BINARY_DIR}/include/miune/version.hpp @ONLY)

# ---- Miune::core (header-only, all platforms) -------------------------------------
add_library(miune_core INTERFACE)
add_library(Miune::core ALIAS miune_core)
set_target_properties(miune_core PROPERTIES EXPORT_NAME core)
target_include_directories(miune_core INTERFACE
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(miune_core INTERFACE cxx_std_23)

set(MIUNE_EXPORTED_TARGETS miune_core)

# ---- Miune::vulkan (optional) ----------------------------------------------------
set(MIUNE_HAS_VULKAN OFF)
if(MIUNE_VULKAN)
  find_package(Vulkan)
  if(Vulkan_FOUND)
    set(MIUNE_HAS_VULKAN ON)
    add_library(miune_vulkan STATIC src/backend/vulkan/vulkan_canvas.cpp)
    if(WIN32)
      target_sources(miune_vulkan PRIVATE
        src/backend/vulkan/dwrite_text.cpp
        src/backend/vulkan/win32_surface.cpp)
      set_source_files_properties(src/backend/vulkan/win32_surface.cpp PROPERTIES
        COMPILE_DEFINITIONS VK_USE_PLATFORM_WIN32_KHR)
      target_link_libraries(miune_vulkan PRIVATE dwrite)
      if(MSVC)
        # A PC without a Vulkan driver has no vulkan-1.dll; a program must still
        # start there, to draw with Direct2D.
        target_link_libraries(miune_vulkan PRIVATE delayimp)
        target_link_options(miune_vulkan INTERFACE /DELAYLOAD:vulkan-1.dll)
      endif()
    else()
      find_package(PkgConfig REQUIRED)
      pkg_check_modules(MIUNE_TEXT REQUIRED IMPORTED_TARGET fontconfig freetype2 harfbuzz)
      target_sources(miune_vulkan PRIVATE
        src/backend/vulkan/wayland_surface.cpp
        src/backend/vulkan/freetype_text.cpp)
      set_source_files_properties(src/backend/vulkan/wayland_surface.cpp PROPERTIES
        COMPILE_DEFINITIONS VK_USE_PLATFORM_WAYLAND_KHR)
      target_link_libraries(miune_vulkan PRIVATE PkgConfig::MIUNE_TEXT)
    endif()
    if(MSVC)
      target_compile_definitions(miune_vulkan PRIVATE _CRT_SECURE_NO_WARNINGS)   # getenv
    endif()
    add_library(Miune::vulkan ALIAS miune_vulkan)
    set_target_properties(miune_vulkan PROPERTIES EXPORT_NAME vulkan)
    target_link_libraries(miune_vulkan
      PUBLIC Miune::core
      PRIVATE Vulkan::Vulkan $<BUILD_INTERFACE:miune_warnings>)
    target_include_directories(miune_vulkan PRIVATE src/backend/vulkan)
    list(APPEND MIUNE_EXPORTED_TARGETS miune_vulkan)
  else()
    message(WARNING "Miune: Vulkan SDK not found; Vulkan backend skipped "
                    "(install the SDK or pass -DMIUNE_VULKAN=OFF to silence this)")
  endif()
endif()

# ---- Miune::win32 (Direct2D + DirectWrite host; Windows only) --------------------
if(WIN32)
  add_library(miune_win32 STATIC
    src/backend/win32/app.cpp
    src/backend/win32/d2d_canvas.cpp
    src/backend/offscreen.cpp)
  add_library(Miune::win32 ALIAS miune_win32)
  set_target_properties(miune_win32 PROPERTIES EXPORT_NAME win32)
  # System libs are PUBLIC so consumers link them transitively.
  target_link_libraries(miune_win32
    PUBLIC Miune::core d2d1 dwrite windowscodecs ole32 user32 advapi32 dwmapi
    PRIVATE $<BUILD_INTERFACE:miune_warnings>)
  if(MIUNE_HAS_VULKAN)
    # What App draws with unless Vulkan cannot start.
    target_link_libraries(miune_win32 PRIVATE Miune::vulkan)
    target_compile_definitions(miune_win32 PRIVATE MIUNE_HAS_VULKAN=1)
  endif()
  list(APPEND MIUNE_EXPORTED_TARGETS miune_win32)
endif()

# ---- Miune::app (what an app links, under one name on every platform) --------------
# Windows: Miune::win32. Linux: a Wayland window, drawn with Vulkan.
if(WIN32)
  add_library(miune_app INTERFACE)
  target_link_libraries(miune_app INTERFACE Miune::win32)
elseif(MIUNE_HAS_VULKAN)
  pkg_check_modules(MIUNE_WINDOW REQUIRED IMPORTED_TARGET
    wayland-client wayland-cursor libdecor-0 xkbcommon)
  add_library(miune_app STATIC
    src/backend/offscreen.cpp
    src/backend/wayland/app.cpp
    src/backend/wayland/keyboard.cpp)
  target_link_libraries(miune_app
    PUBLIC Miune::core
    PRIVATE Miune::vulkan PkgConfig::MIUNE_WINDOW $<BUILD_INTERFACE:miune_warnings>)
  include(MiuneWayland)
  miune_wayland_protocol(miune_app client-header
    stable/viewporter/viewporter.xml
    staging/fractional-scale/fractional-scale-v1.xml)
endif()
if(TARGET miune_app)
  add_library(Miune::app ALIAS miune_app)
  set_target_properties(miune_app PROPERTIES EXPORT_NAME app)
  list(APPEND MIUNE_EXPORTED_TARGETS miune_app)
endif()

# ---- tests / examples -----------------------------------------------------------
if(MIUNE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(MIUNE_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

# ---- install / export: find_package(Miune) -> Miune::core / ::win32 / ::vulkan --
if(MIUNE_INSTALL)
  install(TARGETS ${MIUNE_EXPORTED_TARGETS} EXPORT MiuneTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES ${PROJECT_BINARY_DIR}/include/miune/version.hpp
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/miune)
  install(EXPORT MiuneTargets
    FILE MiuneTargets.cmake
    NAMESPACE Miune::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Miune)

  configure_package_config_file(cmake/MiuneConfig.cmake.in
    ${PROJECT_BINARY_DIR}/MiuneConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Miune)
  # 0.x: minor versions may break the API, so only the same minor is compatible.
  write_basic_package_version_file(${PROJECT_BINARY_DIR}/MiuneConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion)
  install(FILES
    ${PROJECT_BINARY_DIR}/MiuneConfig.cmake
    ${PROJECT_BINARY_DIR}/MiuneConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Miune)
endif()
