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
  endif()
  add_test(NAME ${name} COMMAND miune_${name})
  if(ARG_WORKDIR)
    set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${ARG_WORKDIR})
  endif()
endfunction()

set(MIUNE_DEMO_DIR ${PROJECT_SOURCE_DIR}/examples/demo)

# ---- unit: headless, fast ----------------------------------------------------
foreach(t core dsl effect text focus scroll lazy slider dirty geometry mesh stroke draw_area pointer plot choice key png cursor testing)
  miune_add_test(${t}_tests unit/${t}_tests.cpp)
endforeach()

# Also worth running with -fsanitize=thread.
find_package(Threads REQUIRED)
miune_add_test(shared_state_tests unit/shared_state_tests.cpp LIBS Threads::Threads)

# Several translation units in one program: guards against non-inline
# definitions in the headers (a link error).
miune_add_test(multi_tu_tests unit/multi_tu_tests.cpp)
target_sources(miune_multi_tu_tests PRIVATE unit/multi_tu_other.cpp)

# The library asks for C++20, but a project on C++23 compiles these headers as
# C++23, where std::unique_ptr is constexpr and so stricter about incomplete types.
miune_add_test(cxx23_tests unit/core_tests.cpp)
target_compile_features(miune_cxx23_tests PRIVATE cxx_std_23)

# ---- stress: real demo UI driven through the input path, randomized fuzzing ----
# The fuzzer runs a short default pass in CTest; stress it locally with
#   miune_fuzz_tests --iterations 200000 --seed 7 --sections 32
miune_add_test(fuzz_tests stress/fuzz_tests.cpp)
foreach(t dark_crash lazy_stress strip_stress)
  miune_add_test(${t}_tests stress/${t}_tests.cpp INCLUDES ${MIUNE_DEMO_DIR})
endforeach()

# ---- visual: software rasterizer vs PNG goldens in visual/golden/ ---------------
# Golden paths are relative to the repo root; run with --update to regenerate.
miune_add_test(visual_tests visual/visual_tests.cpp
  INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/visual
  WORKDIR ${PROJECT_SOURCE_DIR})

# ---- backend: Vulkan render + readback vs the software reference ---------------
if(WIN32 AND TARGET miune_vulkan)
  miune_add_test(vulkan_tests backend/vulkan_tests.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/visual
    LIBS Miune::vulkan d2d1 dwrite windowscodecs ole32   # D2D reference text
    WORKDIR ${PROJECT_SOURCE_DIR})
endif()

# ---- backend: the Win32 host loop (opens a real window for a moment) -----------
if(TARGET miune_win32)
  miune_add_test(app_tests backend/app_tests.cpp LIBS Miune::win32)
endif()

# tests/consumer is NOT part of this build: it is a separate project that
# builds against an installed package (see its CMakeLists.txt and CI).
