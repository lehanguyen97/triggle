#pragma once

struct SDL_Window;

// Publishes and polls the window.__triggle_test JS contract (v1) on behalf
// of the Emscripten app: lifecycle counters, device-failure reporting, and
// the frame-boundary resize handshake driven by the Node CDP test driver.
// Web-only; never compiled into native builds.
class WebTestHooks {
public:
  // Reports that the WebGPU device failed to initialize.
  void publish_webgpu_init_failure();
  // Counts one successful submit+present and marks the page ready.
  void publish_frame_rendered();
  // Applies a pending JS resize_requested to the SDL window and sets
  // `resize_pending` so the caller re-runs its resize flow this iteration.
  void poll_resize_request(SDL_Window* window, bool& resize_pending);
  // Completes the resize handshake once the applied size matches the request.
  void publish_resize_applied(int width, int height);

private:
  bool resize_request_active = false;
  int resize_request_width = 0;
  int resize_request_height = 0;
};
