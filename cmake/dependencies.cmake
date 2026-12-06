# Third-party dependencies per platform. glm is shared; SDL3 differs
# (stripped static port zip on web, full shared git build on native);
# googletest is native-only.
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
)

if (EMSCRIPTEN)
  # Browser build: SDL3 from the emsdk port's own zip (same version as
  # --use-port=sdl3), with every subsystem but Video off and the size-strip
  # patch applied. Same approach as the learn_webgpu_sdl3 prototype.
  file(STRINGS ${EMSCRIPTEN_ROOT_PATH}/tools/ports/sdl3.py sdl3_py REGEX "^(VERSION|HASH) = ")
  string(REGEX MATCH "VERSION = '([^']+)'" _ "${sdl3_py}")
  set(sdl3_tag release-${CMAKE_MATCH_1})
  string(REGEX MATCH "HASH = '([^']+)'" _ "${sdl3_py}")
  set(sdl3_hash ${CMAKE_MATCH_1})
  string(REGEX MATCH "\\.(.*)" _ ${sdl3_tag}.zip)
  set(sdl3_url ${EMSCRIPTEN_SYSROOT}/../ports/sdl3.${CMAKE_MATCH_1})
  if (NOT EXISTS ${sdl3_url})
    set(sdl3_url https://github.com/libsdl-org/SDL/archive/${sdl3_tag}.zip)
  endif()
  FetchContent_Declare(sdl3_patched
    URL ${sdl3_url}
    URL_HASH SHA512=${sdl3_hash}
    PATCH_COMMAND patch -p1 -i ${CMAKE_SOURCE_DIR}/platform/web/sdl3_strip.patch)
  foreach(sdl_opt SHARED TEST_LIBRARY EXAMPLES AUDIO GPU RENDER CAMERA JOYSTICK HAPTIC HIDAPI POWER
            DIALOG TRAY OPENGLES OFFSCREEN DUMMYVIDEO)
    set(SDL_${sdl_opt} OFF CACHE BOOL "" FORCE)
  endforeach()
  set(SDL_STATIC ON CACHE BOOL "" FORCE)

  FetchContent_MakeAvailable(glm sdl3_patched)
else()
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
      googletest
      GIT_REPOSITORY https://github.com/google/googletest.git
      GIT_TAG v1.16.0
  )

  FetchContent_MakeAvailable(googletest glm SDL3)
endif()
