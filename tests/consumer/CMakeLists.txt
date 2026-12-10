cmake_minimum_required(VERSION 3.20)
project(MiuneConsumer LANGUAGES CXX)

# Minimal consumer of the INSTALLED Miune package — the same shape a real
# downstream app has. This project is intentionally NOT part of the main
# Miune build; CI (and you) build it against an install prefix:
#
#   cmake --install <build> --prefix <prefix> [--config Release]
#   cmake -S tests/consumer -B out/consumer \
#       -A x64 \
#       -DCMAKE_PREFIX_PATH=<prefix>
#   cmake --build out/consumer --config Release
#   out/consumer/Release/consumer.exe
#
# On Windows, COMPONENTS win32 enforces that the backend is present in the
# installed package; on other platforms the core-only package is used.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(consumer main.cpp)

if(WIN32)
  find_package(Miune 0.1 REQUIRED COMPONENTS win32)
  target_link_libraries(consumer PRIVATE Miune::win32)
else()
  find_package(Miune 0.1 REQUIRED)
  target_link_libraries(consumer PRIVATE Miune::core)
endif()
