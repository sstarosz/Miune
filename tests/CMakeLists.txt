# Miune tests. Every test is a small self-checking console program registered
# with CTest. Run all:  ctest --preset default
#
# miune_add_test(<name> <source> [INCLUDES dir...] [WORKDIR dir])
#   builds miune_<name> from <source>, links Miune::core, registers test <name>.
function(miune_add_test name source)
  cmake_parse_arguments(ARG "" "WORKDIR" "INCLUDES;LIBS" ${ARGN})
  add_executable(miune_${name} ${source})
  target_link_libraries(miune_${name} PRIVATE Miune::core miune_warnings ${ARG_LIBS})
  if(ARG_INCLUDES)
    target_include_directories(miune_${name} PRIVATE ${ARG_INCLUDES})
  endif()
  if(MSVC)
    target_compile_definitions(miune_${name} PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(miune_${name} PRIVATE /bigobj)   # a debug build has too many sections
  endif()
  add_test(NAME ${name} COMMAND miune_${name})
  # test::Scene writes this when a window would not draw something again.
  set_tests_properties(${name} PROPERTIES FAIL_REGULAR_EXPRESSION "Miune scene:")
  if(ARG_WORKDIR)
    set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${ARG_WORKDIR})
  endif()
endfunction()

# ---- unit: headless, fast ----------------------------------------------------
foreach(t core dsl section_coroutine text focus scroll lazy slider dirty geometry mesh stroke draw_area pointer plot choice key png cursor testing arguments tooltip fill table button box number_field grid hover checkbox switch disabled side_panel section foreach text_wrap spacing dialog menu split animation theme)
  miune_add_test(${t}_tests unit/${t}_tests.cpp)
endforeach()

# It makes this mistake on purpose, to see that the check finds it.
set_tests_properties(testing_tests PROPERTIES FAIL_REGULAR_EXPRESSION "")

# Also worth running with -fsanitize=thread.
find_package(Threads REQUIRED)
miune_add_test(cross_thread_state_tests unit/cross_thread_state_tests.cpp LIBS Threads::Threads)
miune_add_test(clipboard_tests unit/clipboard_tests.cpp LIBS Threads::Threads)
miune_add_test(keep_tests unit/keep_tests.cpp LIBS Threads::Threads)
miune_add_test(section_thread_tests unit/section_thread_tests.cpp LIBS Threads::Threads)
miune_add_test(state_tests unit/state_tests.cpp LIBS Threads::Threads)

miune_add_test(text_cache_tests unit/text_cache_tests.cpp
  INCLUDES ${PROJECT_SOURCE_DIR}/src/backend/vulkan)

# Several translation units in one program: guards against non-inline
# definitions in the headers (a link error).
miune_add_test(multi_tu_tests unit/multi_tu_tests.cpp)
target_sources(miune_multi_tu_tests PRIVATE unit/multi_tu_other.cpp)

# ---- docs: the C++ examples of README.md compile ----------------------------------
include(MiuneReadmeExamples)
miune_write_readme_examples(${PROJECT_SOURCE_DIR}/README.md
  ${CMAKE_CURRENT_BINARY_DIR}/docs/readme)
add_library(miune_readme_examples OBJECT docs/readme_examples.cpp)
target_link_libraries(miune_readme_examples PRIVATE Miune::core)
target_include_directories(miune_readme_examples PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/docs)
if(MSVC)
  target_compile_options(miune_readme_examples PRIVATE /EHsc /permissive- /utf-8)
endif()

# ---- stress: real demo UI driven through the input path, randomized fuzzing ----
# The fuzzer runs a short default pass in CTest; stress it locally with
#   miune_fuzz_tests --iterations 200000 --seed 7 --sections 32
miune_add_test(fuzz_tests stress/fuzz_tests.cpp)
foreach(t dark_crash lazy_stress strip_stress)
  miune_add_test(${t}_tests stress/${t}_tests.cpp)
endforeach()

# ---- visual: software rasterizer vs PNG goldens in visual/golden/ ---------------
# Golden paths are relative to the repo root; run with --update to regenerate.
miune_add_test(visual_tests visual/visual_tests.cpp
  INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/visual
  WORKDIR ${PROJECT_SOURCE_DIR})

# ---- backend: Vulkan render + readback vs the software reference ---------------
if(TARGET miune_vulkan)
  # Draws into a picture in memory: no window.
  miune_add_test(vulkan_offscreen_tests backend/vulkan_offscreen_tests.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/visual
    LIBS Miune::vulkan)
  miune_add_test(vulkan_text_tests backend/vulkan_text_tests.cpp LIBS Miune::vulkan)
endif()
if(WIN32 AND TARGET miune_vulkan)
  miune_add_test(vulkan_tests backend/vulkan_tests.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/visual
    LIBS Miune::vulkan d2d1 dwrite windowscodecs ole32   # D2D reference text
    WORKDIR ${PROJECT_SOURCE_DIR})
endif()
foreach(t vulkan_offscreen_tests vulkan_text_tests vulkan_tests)
  if(TEST ${t})
    # Without a Vulkan driver they say so and do nothing.
    set_tests_properties(${t} PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED")
  endif()
endforeach()

# ---- backend: the Win32 host loop (opens a real window for a moment) -----------
if(TARGET miune_win32)
  miune_add_test(app_tests backend/app_tests.cpp LIBS Miune::win32)
endif()
if(TARGET miune_app AND NOT WIN32)
  # The Wayland window, on a compositor inside of the test: nothing shows on
  # the desktop.
  pkg_check_modules(MIUNE_TEST_COMPOSITOR REQUIRED IMPORTED_TARGET wayland-server xkbcommon)
  miune_add_test(wayland_app_tests backend/wayland_app_tests.cpp
    LIBS Miune::app PkgConfig::MIUNE_TEST_COMPOSITOR Threads::Threads)
  miune_wayland_protocol(miune_wayland_app_tests server-header
    stable/xdg-shell/xdg-shell.xml
    stable/viewporter/viewporter.xml
    staging/fractional-scale/fractional-scale-v1.xml)
endif()
if(TARGET miune_app)
  # Draws into a picture in memory: no window.
  miune_add_test(offscreen_tests backend/offscreen_tests.cpp
    INCLUDES ${PROJECT_SOURCE_DIR}/src/backend
    LIBS Miune::app)

  # How long realistic screens take. The test runs a few rounds, to see that it
  # works and that a screen at rest does no work; the times are not checked.
  add_executable(miune_benchmark benchmark/benchmark.cpp)
  target_link_libraries(miune_benchmark PRIVATE Miune::app miune_warnings)
  target_include_directories(miune_benchmark PRIVATE stress)
  add_test(NAME benchmark_quick COMMAND miune_benchmark --quick)
endif()

# ---- examples: each one clicked through at several sizes, with no window -----------
if(TARGET miune_app)
  foreach(example demo drawing live menus split table)
    miune_add_test(example_${example}_tests examples/${example}_tests.cpp
      INCLUDES examples LIBS Miune::app)
  endforeach()
endif()

# An app with every element, used at random. Give it seeds of your own to search longer.
miune_add_test(random_use_tests examples/random_use_tests.cpp INCLUDES examples)

# tests/consumer is NOT part of this build: it is a separate project that
# builds against an installed package (see its CMakeLists.txt and CI).
