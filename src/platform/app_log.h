#pragma once

#include <SDL3/SDL.h>

#include "rhi/rhi.h"

#include <cstdint>

// Shared platform logging helpers: log-and-report wrappers used by the SDL
// application and its extracted modules. The device-tag macro lives with its
// only consumer, sdl_main.cpp.
namespace app_log {

// Logs `operation` with the RHI error code; returns true only for RErr::Ok.
inline bool log_rerr(const char* operation, RErr result) {
  if (result == RErr::Ok) {
    return true;
  }
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %d", operation, static_cast<int32_t>(result));
  return false;
}

// Logs `operation` with SDL_GetError(); always returns false.
inline bool log_sdl_failure(const char* operation) {
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %s", operation, SDL_GetError());
  return false;
}

} // namespace app_log
