cmake_minimum_required(VERSION 4.0 FATAL_ERROR)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)

project(triggle_go)

# No C++ modules are used; avoid GCC module-scan flags that clangd cannot parse.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/toolchain_checks.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake)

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

add_library(rhi INTERFACE)
target_include_directories(rhi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(rhi INTERFACE cxx_std_20)

add_executable(triggle
  src/platform/sdl_main.cpp
  src/platform/sdl_app.cpp
  src/platform/app_options.cpp
  src/platform/triangle_renderer.cpp
  src/platform/offscreen_capture.cpp)

if (EMSCRIPTEN)
  add_library(rhi_webgpu STATIC
    src/rhi/webgpu/webgpu_translate.cpp
    src/rhi/webgpu/webgpu_device.cpp
    src/rhi/webgpu/webgpu_resources.cpp
    src/rhi/webgpu/webgpu_commands.cpp
    src/rhi/webgpu/webgpu_translate.h
    src/rhi/webgpu/webgpu_device.h
    src/rhi/webgpu/webgpu_device_impl.h)
  target_include_directories(rhi_webgpu SYSTEM PRIVATE
    "${EMSCRIPTEN_SYSROOT}/../ports/emdawnwebgpu/emdawnwebgpu_pkg/webgpu/include")
  target_compile_options(rhi_webgpu PRIVATE --use-port=emdawnwebgpu)
  target_link_libraries(rhi_webgpu PUBLIC
    rhi
    SDL3::SDL3-static
    ${CMAKE_DL_LIBS})
  target_link_options(rhi_webgpu PUBLIC --use-port=emdawnwebgpu)

  target_link_libraries(triggle PRIVATE
    rhi_webgpu
    SDL3::SDL3-static)
  # Web-only platform sources (JS test contract hooks + composition).
  target_sources(triggle PRIVATE
    src/platform/web_test_hooks.cpp
    src/platform/sdl_app_web.cpp)
  # SDL's drag-and-drop JS uses FS without declaring it; keep parity with the prototype.
  target_link_options(triggle PRIVATE --use-port=emdawnwebgpu -sALLOW_MEMORY_GROWTH=1
    -sFORCE_FILESYSTEM
    "SHELL:--shell-file ${CMAKE_SOURCE_DIR}/platform/web/shell.html")
  set_target_properties(triggle PROPERTIES SUFFIX ".html"
    LINK_DEPENDS ${CMAKE_SOURCE_DIR}/platform/web/shell.html)
else()
  add_library(rhi_vulkan STATIC
    src/rhi/vulkan/vulkan_impl.cpp
    src/rhi/vulkan/vk_context.cpp
    src/rhi/vulkan/vk_swapchain.cpp
    src/rhi/vulkan/vk_translate.cpp
    src/rhi/vulkan/vk_device.cpp
    src/rhi/vulkan/vk_resources.cpp
    src/rhi/vulkan/vk_commands.cpp
    src/rhi/vulkan/vk_common.h
    src/rhi/vulkan/vk_state.h
    src/rhi/vulkan/vk_context.h
    src/rhi/vulkan/vk_swapchain.h
    src/rhi/vulkan/vk_translate.h
    src/rhi/vulkan/vk_device.h
    src/rhi/vulkan/vk_device_impl.h)
  target_include_directories(rhi_vulkan SYSTEM PRIVATE
    "${volk_include_dir}"
    "${vma_include_dir}"
    "${vulkan_headers_include_dir}")
  target_compile_definitions(rhi_vulkan PRIVATE
    VK_NO_PROTOTYPES
    VMA_VULKAN_VERSION=1003000
    VMA_STATIC_VULKAN_FUNCTIONS=0
    VMA_DYNAMIC_VULKAN_FUNCTIONS=0
    $<$<CONFIG:Debug>:TRIGGLE_VULKAN_DEBUG=1>)
  target_link_libraries(rhi_vulkan PUBLIC
    rhi
    SDL3::SDL3
    ${CMAKE_DL_LIBS})

  target_link_libraries(triggle PRIVATE
    rhi_vulkan
    SDL3::SDL3)
  # Native-only platform sources (test-capture plan driver + composition).
  target_sources(triggle PRIVATE
    src/platform/test_capture.cpp
    src/platform/sdl_app_native.cpp)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/shaders.cmake)

if (NOT EMSCRIPTEN)
  include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests.cmake)
else()
  include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/web_tests.cmake)
endif()

# Keep clangd on the last-built tree. The script no-ops when the root link
# already points here, so repeated builds of one side are silent.
add_custom_target(sync_clangd ALL
  COMMAND "${CMAKE_COMMAND}"
    "-DCLANGD_DB_FILE=${CMAKE_BINARY_DIR}/compile_commands.json"
    -P "${CMAKE_SOURCE_DIR}/cmake/sync_clangd.cmake"
  COMMENT "Checking clangd database link"
  VERBATIM)
