#include "platform/web_test_hooks.h"

#include <emscripten.h>

#include <SDL3/SDL.h>

#include "platform/app_log.h"

void WebTestHooks::publish_webgpu_init_failure() {
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    window.__triggle_test.error = "WebGPU device failed to initialize";
  });
}

void WebTestHooks::publish_frame_rendered() {
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    window.__triggle_test.frames = (window.__triggle_test.frames | 0) + 1;
    window.__triggle_test.ready = true;
  });
}

void WebTestHooks::poll_resize_request(SDL_Window* window, bool& resize_pending) {
  if (resize_request_active) {
    return;
  }
  // clang-format off: keep the pinned JS payload bytes stable.
  const int requested_width = EM_ASM_INT({
    return window.__triggle_test && window.__triggle_test.resize_requested
      ? (window.__triggle_test.resize_requested.width | 0) : 0;
  });
  const int requested_height = EM_ASM_INT({
    return window.__triggle_test && window.__triggle_test.resize_requested
      ? (window.__triggle_test.resize_requested.height | 0) : 0;
  });
  // clang-format on
  if (requested_width <= 0 || requested_height <= 0) {
    return;
  }
  if (!SDL_SetWindowSize(window, requested_width, requested_height)) {
    app_log::log_sdl_failure("SDL_SetWindowSize");
    return;
  }
  resize_request_width = requested_width;
  resize_request_height = requested_height;
  resize_request_active = true;
  // SDL_SetWindowSize updates the canvas and the window's pixel size; force
  // the pending flow so this iteration's check calls device.resize.
  resize_pending = true;
}

void WebTestHooks::publish_resize_applied(int width, int height) {
  if (!resize_request_active || width != resize_request_width || height != resize_request_height) {
    return;
  }
  // clang-format off: keep the pinned JS payload bytes stable.
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    window.__triggle_test.resize_applied = ({ width: $0, height: $1 });
    window.__triggle_test.resize_requested = null;
  }, width, height);
  // clang-format on
  resize_request_active = false;
}
