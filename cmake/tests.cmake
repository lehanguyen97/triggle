# Native-only tests: core, RHI CPU/layout, Vulkan software triangle, and
# the Lavapipe ICD lookup. Included under if(NOT EMSCRIPTEN) by the caller.
enable_testing()

# The app itself hosts the native test-capture entries; it reuses the shared
# pixel baseline helpers and writes artifacts next to the gtest suites.
target_include_directories(triggle PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_compile_definitions(triggle PRIVATE
  TRIGGLE_TEST_BASELINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/baselines"
  TRIGGLE_TEST_ARTIFACT_DIR="${CMAKE_CURRENT_BINARY_DIR}/test_artifacts")

add_executable(tests
  tests/board_test.cpp
  tests/camera_test.cpp)
target_include_directories(tests PRIVATE src/core)
target_link_libraries(tests PRIVATE
  core
  GTest::gtest_main)
add_test(NAME core COMMAND tests)

add_executable(rhi_tests
  tests/rhi_handle_test.cpp
  tests/rhi_cmd_state_test.cpp
  tests/rhi_layout_test.cpp
  tests/app_options_test.cpp
  src/platform/app_options.cpp)
target_include_directories(rhi_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${shader_output_dir}")
target_link_libraries(rhi_tests PRIVATE GTest::gtest_main)
add_dependencies(rhi_tests quad_shaders)

add_executable(rhi_vulkan_tests
  tests/rhi_vulkan_triangle_test.cpp
  tests/rhi_vulkan_resize_test.cpp)
target_include_directories(rhi_vulkan_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${shader_output_dir}")
target_link_libraries(rhi_vulkan_tests PRIVATE
  rhi_vulkan
  SDL3::SDL3
  GTest::gtest_main)
target_compile_definitions(rhi_vulkan_tests PRIVATE
  SDL_MAIN_HANDLED
  TRIGGLE_TEST_BASELINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/baselines"
  TRIGGLE_TEST_ARTIFACT_DIR="${CMAKE_CURRENT_BINARY_DIR}/test_artifacts")
if (APPLE)
  set_property(TARGET rhi_vulkan_tests APPEND PROPERTY
    BUILD_RPATH "/usr/local/lib" "${vulkan_sdk}/lib")
endif()
add_dependencies(rhi_vulkan_tests quad_shaders)

add_test(NAME rhi_cpu COMMAND rhi_tests)
add_test(NAME vulkan_headless
  COMMAND rhi_vulkan_tests --gtest_filter=HeadlessVulkanTest.*)
set_tests_properties(vulkan_headless PROPERTIES
  LABELS "vulkan;headless"
  TIMEOUT 60)
add_test(NAME shader_artifacts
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
  add_test(NAME vulkan_software COMMAND rhi_vulkan_tests)
  set_tests_properties(vulkan_software PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;VK_ICD_FILENAMES=${TRIGGLE_VULKAN_TEST_ICD};TRIGGLE_STRICT_BASELINE=1"
    LABELS "vulkan;software"
    TIMEOUT 60)

  add_test(NAME vulkan_app_triangle COMMAND triggle
    --test-capture vulkan_app_triangle
    --test-size 320x240
    --frames 3)
  set_tests_properties(vulkan_app_triangle PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;VK_ICD_FILENAMES=${TRIGGLE_VULKAN_TEST_ICD};TRIGGLE_STRICT_BASELINE=1"
    LABELS "vulkan;software"
    TIMEOUT 60)

  add_test(NAME vulkan_app_resize COMMAND triggle
    --test-capture vulkan_app_resize
    --test-size 320x240
    --test-resize 640x480,320x240,1024x768,333x777
    --test-zero-resize
    --frames 7)
  set_tests_properties(vulkan_app_resize PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;VK_ICD_FILENAMES=${TRIGGLE_VULKAN_TEST_ICD};TRIGGLE_STRICT_BASELINE=1"
    LABELS "vulkan;software"
    TIMEOUT 60)
else()
  message(STATUS
    "Lavapipe ICD unavailable; skipping vulkan_software. Set the "
    "TRIGGLE_VULKAN_TEST_ICD cache variable or environment variable to a Lavapipe ICD JSON file.")
endif()
