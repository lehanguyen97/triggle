# Point the repo-root compile_commands.json symlink (which clangd reads) at
# the given build dir's database, but only when it points elsewhere.
#
# Usage: cmake -DCLANGD_DB_FILE=<build dir>/compile_commands.json -P cmake/sync_clangd.cmake

if (NOT DEFINED CLANGD_DB_FILE OR "${CLANGD_DB_FILE}" STREQUAL "")
  message(FATAL_ERROR "Pass -DCLANGD_DB_FILE=<build dir>/compile_commands.json")
endif()

get_filename_component(source_dir "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(root_link "${source_dir}/compile_commands.json")

if (NOT EXISTS "${CLANGD_DB_FILE}")
  message(STATUS "sync_clangd: ${CLANGD_DB_FILE} not present yet; leaving clangd link alone.")
  return()
endif()

file(REAL_PATH "${CLANGD_DB_FILE}" wanted_real)

set(do_link TRUE)
if (IS_SYMLINK "${root_link}")
  file(REAL_PATH "${root_link}" current_real)
  if (current_real STREQUAL wanted_real)
    set(do_link FALSE)
  endif()
endif()

if (do_link)
  file(REMOVE "${root_link}")
  file(CREATE_LINK "${CLANGD_DB_FILE}" "${root_link}" SYMBOLIC)
  message(STATUS "sync_clangd: clangd now reads ${root_link} -> ${CLANGD_DB_FILE}")
else()
  message(STATUS "sync_clangd: clangd already reads ${root_link}")
endif()
