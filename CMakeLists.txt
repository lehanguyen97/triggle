cmake_minimum_required(VERSION 3.20)
project(triggle_go VERSION 0.0.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# M0: core only. M1+: add SDL3 FetchContent, slangc custom command (see docs/implementation-plan.md).
add_library(core STATIC
  src/core/board.cpp
)
target_include_directories(core PUBLIC src)
