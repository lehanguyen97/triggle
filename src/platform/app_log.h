#pragma once

#include <SDL3/SDL.h>

#include "rhi/rhi.h"

#include <cstdint>

namespace app_log {

inline bool log_rhi_error(const char* operation, rhi::Error result) {
  if (result == rhi::Error::Ok) {
    return true;
  }
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %d", operation, static_cast<int32_t>(result));
  return false;
}

inline bool log_sdl_failure(const char* operation) {
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s failed: %s", operation, SDL_GetError());
  return false;
}

} // namespace app_log
