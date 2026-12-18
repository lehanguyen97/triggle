#include "platform/web_test_hooks.h"

#include <emscripten.h>

#include <SDL3/SDL.h>

#include "platform/app_log.h"

void WebTestHooks::initialize() {
  // clang-format off: keep the pinned JS payload bytes stable.
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    var test = window.__triggle_test;
    test.version = 1;
    if (test.frames === undefined) test.frames = 0;
    if (test.ready === undefined) test.ready = false;
    if (test.error === undefined) test.error = null;
    if (test.device_error === undefined) test.device_error = null;
    if (test.readback === undefined) test.readback = null;
    if (test.resize_requested === undefined) test.resize_requested = null;
    if (test.resize_applied === undefined) test.resize_applied = null;
  });
  // clang-format on
}

void WebTestHooks::publish_webgpu_init_failure() {
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    window.__triggle_test.error = "WebGPU device failed to initialize";
  });
}

void WebTestHooks::publish_device_error(std::string_view message) {
  if (message.empty()) {
    return;
  }
  // clang-format off: keep the pinned JS payload bytes stable.
  EM_ASM(
    {
      window.__triggle_test = window.__triggle_test || {};
      window.__triggle_test.device_error = UTF8ToString($0, $1);
    },
    message.data(), static_cast<int>(message.size()));
  // clang-format on
}

void WebTestHooks::publish_frame_rendered() {
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    window.__triggle_test.frames = (window.__triggle_test.frames | 0) + 1;
    window.__triggle_test.ready = true;
  });
}

bool WebTestHooks::consume_capture_request() {
  // clang-format off: keep the pinned JS payload bytes stable.
  return EM_ASM_INT({
    if (window.__triggle_test && window.__triggle_test.capture_requested) {
      window.__triggle_test.capture_requested = false;
      return 1;
    }
    return 0;
  }) != 0;
  // clang-format on
}

void WebTestHooks::publish_readback_ok(std::span<const uint8_t> rgba, uint32_t width, uint32_t height) {
  // clang-format off: keep the pinned JS payload bytes stable.
  EM_ASM(
    {
      try {
        var start = Number($0);
        var bytes = HEAPU8.subarray(start, start + Number($1));
        var chunks = [];
        var chunk_size = 0x8000;
        for (var offset = 0; offset < bytes.length; offset += chunk_size) {
          chunks.push(String.fromCharCode.apply(null, bytes.subarray(offset, offset + chunk_size)));
        }
        var encoded = btoa(chunks.join(""));
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: 1, width: $2, height: $3, base64: encoded });
      } catch (error) {
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: -3, error: String(error) });
      }
    },
    rgba.data(), static_cast<uint32_t>(rgba.size()), width, height);
  // clang-format on
}

void WebTestHooks::publish_readback_error(int status, const char* error) {
  // clang-format off: keep the pinned JS payload bytes stable.
  EM_ASM(
    {
      window.__triggle_test = window.__triggle_test || {};
      window.__triggle_test.readback = ({ status: $0, error: $1 ? UTF8ToString($1) : "unknown error" });
    },
    status, error);
  // clang-format on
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
