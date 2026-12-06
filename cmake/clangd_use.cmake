# Flip the repo-root compile_commands.json symlink that clangd reads,
# refreshing the target build dir first (reuses its cache, so the web
# toolchain is preserved).
#
# Usage:
#   cmake -DCLANGD_DB=build -P cmake/clangd_use.cmake
#   cmake -DCLANGD_DB=build-web -P cmake/clangd_use.cmake

if (NOT DEFINED CLANGD_DB OR "${CLANGD_DB}" STREQUAL "")
  message(FATAL_ERROR "Pass -DCLANGD_DB=<build dir, e.g. build or build-web>")
endif()

get_filename_component(source_dir "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(build_dir "${source_dir}/${CLANGD_DB}")

if (NOT EXISTS "${build_dir}/CMakeCache.txt")
  message(FATAL_ERROR
    "${build_dir} is not configured. Configure it first:\n"
    "  native: cmake -B ${CLANGD_DB}\n"
    "  web:    emcmake cmake -B ${CLANGD_DB} -G Ninja")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -B "${build_dir}"
  RESULT_VARIABLE refresh_result)
if (NOT refresh_result EQUAL 0)
  message(FATAL_ERROR "Refreshing ${build_dir} failed.")
endif()

set(db_file "${build_dir}/compile_commands.json")
if (NOT EXISTS "${db_file}")
  message(FATAL_ERROR "${db_file} missing after refresh.")
endif()

set(root_link "${source_dir}/compile_commands.json")
if (EXISTS "${root_link}" OR IS_SYMLINK "${root_link}")
  file(REMOVE "${root_link}")
endif()
file(CREATE_LINK "${db_file}" "${root_link}" SYMBOLIC)
message(STATUS "clangd now reads ${root_link} -> ${db_file}")
