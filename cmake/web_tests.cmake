# Web-only tests: the Node CDP driver (tests/web/driver.mjs) loads
# build-web/triggle.html in headless Chromium + SwiftShader, reads back the
# triangle through the versioned `window.__triggle_test` contract, and asserts
# the pixels. webgpu_software_node covers one surface size; webgpu_resize_node
# runs the same scenarios at several sizes. webgpu_driver_mock exercises the
# driver against the contract-v1 mock page; shader_artifacts_wgsl validates the
# web WGSL artifact.
# Included under if(EMSCRIPTEN) by the caller; native tests live in tests.cmake.
enable_testing()

# --- Node CDP driver --------------------------------------------------------
# The driver needs the global WebSocket introduced in Node.js 22; Chromium
# availability is checked at runtime (exit code 77 skips the CTest entry).
find_program(NODE_EXECUTABLE node)
if (NODE_EXECUTABLE)
  execute_process(
    COMMAND "${NODE_EXECUTABLE}" --version
    OUTPUT_VARIABLE node_version_text
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE node_version_result)
  set(node_major_version "")
  if (node_version_result EQUAL 0)
    string(REGEX MATCH "^v([0-9]+)" node_version_match "${node_version_text}")
    if (node_version_match)
      set(node_major_version "${CMAKE_MATCH_1}")
    endif()
  endif()

  if (node_major_version AND node_major_version GREATER_EQUAL 22)
    add_test(NAME webgpu_driver_mock
      COMMAND "${NODE_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/web/driver.mjs"
        --serve-dir "${CMAKE_CURRENT_SOURCE_DIR}/tests/web"
        --page "mock_page.html"
        --sizes "2x2"
        --label "mock"
        --baseline-dir "${CMAKE_CURRENT_SOURCE_DIR}/tests/web"
        --artifact-dir "${CMAKE_CURRENT_BINARY_DIR}/test_artifacts")
    set_tests_properties(webgpu_driver_mock PROPERTIES
      SKIP_RETURN_CODE 77
      LABELS "webgpu;software"
      TIMEOUT 120)

    add_test(NAME webgpu_software_node
      COMMAND "${NODE_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/web/driver.mjs"
        --serve-dir "${CMAKE_CURRENT_BINARY_DIR}"
        --page "triggle.html"
        --label "webgpu_software"
        --artifact-dir "${CMAKE_CURRENT_BINARY_DIR}/test_artifacts")
    set_tests_properties(webgpu_software_node PROPERTIES
      SKIP_RETURN_CODE 77
      LABELS "webgpu;software"
      TIMEOUT 120)

    add_test(NAME webgpu_resize_node
      COMMAND "${NODE_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/web/driver.mjs"
        --serve-dir "${CMAKE_CURRENT_BINARY_DIR}"
        --page "triggle.html"
        --sizes "800x600,640x480,320x240,1024x768,800x600"
        --label "webgpu_resize"
        --artifact-dir "${CMAKE_CURRENT_BINARY_DIR}/test_artifacts")
    set_tests_properties(webgpu_resize_node PROPERTIES
      SKIP_RETURN_CODE 77
      LABELS "webgpu;software"
      TIMEOUT 240)
  else()
    message(WARNING
      "Node.js >= 22 is required for the web CDP driver; found "
      "'${node_version_text}' at ${NODE_EXECUTABLE}. Skipping webgpu_driver_mock.")
  endif()
else()
  message(WARNING
    "Node.js not found; skipping webgpu_driver_mock. Install Node.js >= 22 to run "
    "the web CDP driver.")
endif()

# --- WGSL-only shader artifact check ----------------------------------------
add_test(NAME shader_artifacts_wgsl
  COMMAND "${CMAKE_COMMAND}"
    "-DOUTPUT_WGSL=${quad_wgsl}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shader_artifacts.cmake")
set_tests_properties(shader_artifacts_wgsl PROPERTIES
  LABELS "webgpu;shaders"
  TIMEOUT 60)

