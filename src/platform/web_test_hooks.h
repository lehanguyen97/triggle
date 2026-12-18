#pragma once

#include <cstdint>
#include <span>
#include <string_view>

struct SDL_Window;

// Web-only bridge for the window.__triggle_test JS contract (v1).
class WebTestHooks {
public:
  // Seeds default v1 fields without clobbering fields already set by the test driver.
  void initialize();
  void publish_webgpu_init_failure();
  void publish_device_error(std::string_view message);
  void publish_frame_rendered();
  bool consume_capture_request();
  void publish_readback_ok(std::span<const uint8_t> rgba, uint32_t width, uint32_t height);
  void publish_readback_error(int status, const char* error);
  void poll_resize_request(SDL_Window* window, bool& resize_pending);
  void publish_resize_applied(int width, int height);

private:
  bool resize_request_active = false;
  int resize_request_width = 0;
  int resize_request_height = 0;
};
