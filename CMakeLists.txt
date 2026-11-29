cmake_minimum_required(VERSION 3.20 FATAL_ERROR)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)

project(triggle_go)

if (NOT IS_DIRECTORY $ENV{VULKAN_SDK})
  MESSAGE(STATUS "Vulkan SDK not detected (Vulkan backend disabled until M1)")
else()
  MESSAGE(STATUS "Vulkan SDK in $ENV{VULKAN_SDK}")
endif()

include_directories(SYSTEM $ENV{VULKAN_SDK}/include)

FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.8
    OVERRIDE_FIND_PACKAGE
)
set(SDL_X11 OFF CACHE BOOL "" FORCE)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
)

FetchContent_MakeAvailable(glm SDL3)

add_library(core STATIC
  src/core/board.cpp
  src/core/board.h
  src/core/camera.cpp
  src/core/camera.h
  src/core/picking.h
  src/core/board_debug.cpp
  src/core/board_debug.h)
target_compile_definitions(core PUBLIC
  GLM_FORCE_RADIANS
  GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_link_libraries(core PUBLIC glm)

enable_testing()
add_executable(tests
  tests/board_test.cpp
  tests/camera_test.cpp
  tests/test_assert.h
  tests/test_cases.h
  tests/test_main.cpp)
target_include_directories(tests PRIVATE src/core)
target_link_libraries(tests PRIVATE core)
add_test(NAME m0_core COMMAND tests)
