# Toolchain checks: slangc everywhere, full Vulkan SDK on native only.
# Sets: slangc_executable, plus vulkan_sdk/volk_include_dir/vma_include_dir/
# vulkan_headers_include_dir/spirv_val_executable on native builds.
if (EMSCRIPTEN)
  find_program(slangc_executable NAMES slangc HINTS "$ENV{VULKAN_SDK}" PATH_SUFFIXES bin)
  if (NOT slangc_executable)
    message(FATAL_ERROR
      "slangc is required to compile shaders/quad.slang to WGSL. Install the Vulkan SDK and set the "
      "VULKAN_SDK environment variable to its root directory (containing bin/slangc), or put slangc "
      "on PATH.")
  endif()
else()
  if (NOT DEFINED ENV{VULKAN_SDK} OR "$ENV{VULKAN_SDK}" STREQUAL "")
    message(FATAL_ERROR
      "Vulkan SDK is required for M1. Install the Vulkan SDK and set the "
      "VULKAN_SDK environment variable to its root directory (containing "
      "include/ and bin/).")
  endif()

  set(vulkan_sdk "$ENV{VULKAN_SDK}")
  find_path(volk_include_dir NAMES volk/volk.h HINTS "${vulkan_sdk}" PATH_SUFFIXES include NO_DEFAULT_PATH)
  find_path(vma_include_dir NAMES vma/vk_mem_alloc.h HINTS "${vulkan_sdk}" PATH_SUFFIXES include NO_DEFAULT_PATH)
  find_path(vulkan_headers_include_dir NAMES vulkan/vulkan.h HINTS "${vulkan_sdk}" PATH_SUFFIXES include NO_DEFAULT_PATH)
  find_program(slangc_executable NAMES slangc HINTS "${vulkan_sdk}" PATH_SUFFIXES bin NO_DEFAULT_PATH)
  find_program(spirv_val_executable NAMES spirv-val HINTS "${vulkan_sdk}" PATH_SUFFIXES bin NO_DEFAULT_PATH)

  if (NOT volk_include_dir OR NOT vma_include_dir OR NOT vulkan_headers_include_dir
      OR NOT slangc_executable OR NOT spirv_val_executable)
    message(FATAL_ERROR
      "The Vulkan SDK at '${vulkan_sdk}' is incomplete for M1. Expected "
      "include/volk/volk.h, include/vma/vk_mem_alloc.h, include/vulkan/vulkan.h, "
      "bin/slangc, and bin/spirv-val. Reinstall the SDK or correct VULKAN_SDK.")
  endif()
endif()
