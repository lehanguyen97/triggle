# Shader pipeline: slangc compiles quad.slang to WGSL (both) and SPIR-V
# (native). Each backend embeds only its own artifact. The tail (quad_shaders
# target + consumer wiring) is shared via quad_shader_deps/shader_backend_lib.
set(shader_output_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(quad_shader_source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.slang")
set(quad_wgsl "${shader_output_dir}/quad.wgsl")

set(quad_slang_common_args
  -entry vertex_main
  -stage vertex
  -entry fragment_main
  -stage fragment
  -matrix-layout-column-major
  -warnings-as-errors all)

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

if (EMSCRIPTEN)
  set(shader_backend_lib rhi_webgpu)
  set(shader_wgsl_embed_script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_quad_wgsl.cmake")
  set(quad_wgsl_header "${shader_output_dir}/quad_wgsl.h")

  add_custom_command(
    OUTPUT "${quad_wgsl_header}"
    COMMAND "${CMAKE_COMMAND}"
      "-DINPUT_WGSL=${quad_wgsl}"
      "-DOUTPUT_HEADER=${quad_wgsl_header}"
      -P "${shader_wgsl_embed_script}"
    DEPENDS
      "${quad_wgsl}"
      "${shader_wgsl_embed_script}"
    COMMENT "Embedding quad WGSL"
    VERBATIM)

  set(quad_shader_deps "${quad_wgsl}" "${quad_wgsl_header}")
else()
  set(shader_backend_lib rhi_vulkan)
  set(shader_embed_script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_quad_spv.cmake")
  set(shader_artifact_check_script "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shader_artifacts.cmake")
  set(quad_spv "${shader_output_dir}/quad.spv")
  set(quad_reflection_json "${shader_output_dir}/quad_reflection.json")
  set(quad_spv_header "${shader_output_dir}/quad_spv.h")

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

  set(quad_shader_deps "${quad_spv}" "${quad_wgsl}" "${quad_reflection_json}" "${quad_spv_header}")
endif()

add_custom_target(quad_shaders
  DEPENDS
    ${quad_shader_deps})

target_include_directories(${shader_backend_lib} PRIVATE "${shader_output_dir}")
target_include_directories(triggle PRIVATE "${shader_output_dir}")
add_dependencies(${shader_backend_lib} quad_shaders)
add_dependencies(triggle quad_shaders)
