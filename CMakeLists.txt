cmake_minimum_required(VERSION 4.0 FATAL_ERROR)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)

project(triggle_go)

# No C++ modules are used; avoid GCC module-scan flags that clangd cannot parse.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if (NOT DEFINED ENV{VULKAN_SDK} OR "$ENV{VULKAN_SDK}" STREQUAL "")
  message(FATAL_ERROR
    "Vulkan SDK is required for M1. Install the Vulkan SDK and set the "
    "VULKAN_SDK environment variable to its root directory (containing "
    "include/ and bin/).")
endif()

set(vulkan_sdk "$ENV{VULKAN_SDK}")
find_path(volk_include_dir
  NAMES volk/volk.h
  HINTS "${vulkan_sdk}"
  PATH_SUFFIXES include
  NO_DEFAULT_PATH)
find_path(vma_include_dir
  NAMES vma/vk_mem_alloc.h
  HINTS "${vulkan_sdk}"
  PATH_SUFFIXES include
  NO_DEFAULT_PATH)
find_path(vulkan_headers_include_dir
  NAMES vulkan/vulkan.h
  HINTS "${vulkan_sdk}"
  PATH_SUFFIXES include
  NO_DEFAULT_PATH)
find_program(slangc_executable
  NAMES slangc
  HINTS "${vulkan_sdk}"
  PATH_SUFFIXES bin
  NO_DEFAULT_PATH)
find_program(spirv_val_executable
  NAMES spirv-val
  HINTS "${vulkan_sdk}"
  PATH_SUFFIXES bin
  NO_DEFAULT_PATH)

if (NOT volk_include_dir OR NOT vma_include_dir OR NOT vulkan_headers_include_dir
    OR NOT slangc_executable OR NOT spirv_val_executable)
  message(FATAL_ERROR
    "The Vulkan SDK at '${vulkan_sdk}' is incomplete for M1. Expected "
    "include/volk/volk.h, include/vma/vk_mem_alloc.h, include/vulkan/vulkan.h, "
    "bin/slangc, and bin/spirv-val. Reinstall the SDK or correct VULKAN_SDK.")
endif()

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

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.16.0
)

FetchContent_MakeAvailable(googletest glm SDL3)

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
  tests/camera_test.cpp)
target_include_directories(tests PRIVATE src/core)
target_link_libraries(tests PRIVATE
  core
  GTest::gtest_main)
add_test(NAME m0_core COMMAND tests)

add_library(rhi INTERFACE)
target_include_directories(rhi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(rhi INTERFACE cxx_std_20)

add_library(rhi_vulkan STATIC
  src/rhi/vulkan/vulkan_impl.cpp
  src/rhi/vulkan/vk_context.cpp
  src/rhi/vulkan/vk_swapchain.cpp
  src/rhi/vulkan/vk_device.cpp
  src/rhi/vulkan/vk_common.h
  src/rhi/vulkan/vk_state.h
  src/rhi/vulkan/vk_context.h
  src/rhi/vulkan/vk_swapchain.h
  src/rhi/vulkan/vk_device.h)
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

add_executable(triggle
  src/platform/sdl_main.cpp)
target_link_libraries(triggle PRIVATE
  rhi_vulkan
  SDL3::SDL3)

set(shader_output_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(quad_shader_source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.slang")
set(shader_embed_script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_quad_spv.cmake")
set(shader_artifact_check_script "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shader_artifacts.cmake")
set(quad_spv "${shader_output_dir}/quad.spv")
set(quad_wgsl "${shader_output_dir}/quad.wgsl")
set(quad_reflection_json "${shader_output_dir}/quad_reflection.json")
set(quad_spv_header "${shader_output_dir}/quad_spv.h")

set(quad_slang_common_args
  -entry vertex_main
  -stage vertex
  -entry fragment_main
  -stage fragment
  -matrix-layout-column-major
  -warnings-as-errors all)

add_custom_command(
  OUTPUT "${quad_spv}" "${quad_reflection_json}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_output_dir}"
  COMMAND "${slangc_executable}"
    "${quad_shader_source}"
    ${quad_slang_common_args}
    -target spirv
    -profile spirv_1_5
    -fvk-use-entrypoint-name
    -o "${quad_spv}"
    -reflection-json "${quad_reflection_json}"
  DEPENDS
    "${quad_shader_source}"
    "${slangc_executable}"
  COMMENT "Compiling quad.slang to SPIR-V and reflection JSON"
  VERBATIM)

add_custom_command(
  OUTPUT "${quad_wgsl}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_output_dir}"
  COMMAND "${slangc_executable}"
    "${quad_shader_source}"
    ${quad_slang_common_args}
    -target wgsl
    -o "${quad_wgsl}"
  DEPENDS
    "${quad_shader_source}"
    "${slangc_executable}"
  COMMENT "Compiling quad.slang to WGSL"
  VERBATIM)

add_custom_command(
  OUTPUT "${quad_spv_header}"
  COMMAND "${spirv_val_executable}" --target-env vulkan1.3 "${quad_spv}"
  COMMAND "${CMAKE_COMMAND}"
    "-DINPUT_SPV=${quad_spv}"
    "-DOUTPUT_HEADER=${quad_spv_header}"
    -P "${shader_embed_script}"
  DEPENDS
    "${quad_spv}"
    "${shader_embed_script}"
    "${spirv_val_executable}"
  COMMENT "Validating and embedding quad SPIR-V"
  VERBATIM)

add_custom_target(quad_shaders
  DEPENDS
    "${quad_spv}"
    "${quad_wgsl}"
    "${quad_reflection_json}"
    "${quad_spv_header}")

target_include_directories(rhi_vulkan PRIVATE "${shader_output_dir}")
target_include_directories(triggle PRIVATE "${shader_output_dir}")
add_dependencies(rhi_vulkan quad_shaders)
add_dependencies(triggle quad_shaders)

add_executable(rhi_tests
  tests/rhi_handle_test.cpp
  tests/rhi_cmd_state_test.cpp
  tests/rhi_layout_test.cpp)
target_include_directories(rhi_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${shader_output_dir}")
target_link_libraries(rhi_tests PRIVATE GTest::gtest_main)
add_dependencies(rhi_tests quad_shaders)

add_executable(rhi_vulkan_tests
  tests/rhi_vulkan_triangle_test.cpp)
target_include_directories(rhi_vulkan_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${shader_output_dir}")
target_link_libraries(rhi_vulkan_tests PRIVATE
  rhi_vulkan
  SDL3::SDL3
  GTest::gtest_main)
target_compile_definitions(rhi_vulkan_tests PRIVATE SDL_MAIN_HANDLED)
add_dependencies(rhi_vulkan_tests quad_shaders)

add_test(NAME m1_rhi_cpu COMMAND rhi_tests)
add_test(NAME m1_shader_artifacts
  COMMAND "${CMAKE_COMMAND}"
    "-DINPUT_JSON=${quad_reflection_json}"
    "-DINPUT_SPV=${quad_spv}"
    "-DOUTPUT_SPV_HEADER=${quad_spv_header}"
    "-DOUTPUT_WGSL=${quad_wgsl}"
    "-DSPIRV_VAL_EXECUTABLE=${spirv_val_executable}"
    -P "${shader_artifact_check_script}")

if (NOT "$ENV{TRIGGLE_VULKAN_TEST_ICD}" STREQUAL "")
  set(TRIGGLE_VULKAN_TEST_ICD "$ENV{TRIGGLE_VULKAN_TEST_ICD}")
elseif (NOT "$ENV{VK_ICD_FILENAMES}" STREQUAL "" AND EXISTS "$ENV{VK_ICD_FILENAMES}")
  set(TRIGGLE_VULKAN_TEST_ICD "$ENV{VK_ICD_FILENAMES}")
else()
  set(triggle_vulkan_test_icd_names lvp_icd.json)
  if (CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    list(PREPEND triggle_vulkan_test_icd_names "lvp_icd.x86_64.json")
  elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    list(PREPEND triggle_vulkan_test_icd_names "lvp_icd.aarch64.json")
  elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$")
    list(PREPEND triggle_vulkan_test_icd_names "lvp_icd.i686.json")
  endif()
  find_file(TRIGGLE_VULKAN_TEST_ICD
    NAMES ${triggle_vulkan_test_icd_names}
    PATHS
      "/etc/vulkan/icd.d"
      "/usr/share/vulkan/icd.d"
      "/usr/local/share/vulkan/icd.d"
      "${vulkan_sdk}/share/vulkan/icd.d"
    NO_DEFAULT_PATH)
endif()

if (TRIGGLE_VULKAN_TEST_ICD AND EXISTS "${TRIGGLE_VULKAN_TEST_ICD}")
  message(STATUS "Lavapipe Vulkan test ICD: ${TRIGGLE_VULKAN_TEST_ICD}")
  add_test(NAME m1_vulkan_software COMMAND rhi_vulkan_tests)
  set_tests_properties(m1_vulkan_software PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;VK_ICD_FILENAMES=${TRIGGLE_VULKAN_TEST_ICD}"
    LABELS "vulkan;software"
    TIMEOUT 60)
else()
  message(STATUS
    "Lavapipe ICD unavailable; skipping m1_vulkan_software. Set the "
    "TRIGGLE_VULKAN_TEST_ICD cache variable or environment variable to a Lavapipe ICD JSON file.")
endif()
