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
# COMPONENTS app enforces that the window is in the installed package.

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(consumer main.cpp)

find_package(Miune 0.2 REQUIRED COMPONENTS app)
target_link_libraries(consumer PRIVATE Miune::app)
