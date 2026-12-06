#include "platform/sdl_app.h"

#include "platform/web_test_hooks.h"
#include "quad_layout.h"
#include "quad_wgsl.h"
#include "rhi/webgpu/webgpu_device.h"

#include <new>
#include <optional>

namespace {
// Web (Emscripten/WebGPU) composition: fixed-size canvas, asynchronous
// browser device with deferred renderer creation, and the window.__triggle_test
// JS contract driven by the Node CDP test driver.
class WebSdlApp final : public SdlApp {
public:
  WebSdlApp()
      : SdlApp(device_, "WebGPUDevice",
          RShaderBlob{nullptr, 0, QUAD_WGSL, QUAD_WGSL_SIZE, quad_shader::QUAD_VERTEX_ENTRY,
            quad_shader::QUAD_FRAGMENT_ENTRY}) {}

protected:
  SDL_Window* make_window() override {
    // Resizable canvas surface: with SDL_WINDOW_RESIZABLE set, the
    // Emscripten driver syncs the canvas buffer to the CSS size on
    // browser-window resizes and posts SDL_EVENT_WINDOW_RESIZED into the
    // shared pending-resize flow. The browser device still arrives
    // asynchronously; resources are created on the first ready frame in
    // iterate().
    SDL_Window* created =
      SDL_CreateWindow("Triggle", sdl_app::WINDOW_WIDTH, sdl_app::WINDOW_HEIGHT, SDL_WINDOW_RESIZABLE);
    if (!created) {
      app_log::log_sdl_failure("SDL_CreateWindow");
    }
    return created;
  }

  bool after_device_init() override {
    renderer_created = false;
    return true;
  }

  std::optional<SDL_AppResult> device_settled() override {
    if (device_.is_failed()) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "WebGPU device failed to initialize");
      web_hooks.publish_webgpu_init_failure();
      return SDL_APP_FAILURE;
    }
    if (!device_.is_ready()) {
      return SDL_APP_CONTINUE;
    }
    if (!renderer_created) {
      if (!create_renderer()) {
        return SDL_APP_FAILURE;
      }
    }
    web_hooks.poll_resize_request(window, resize_pending);
    return std::nullopt;
  }

  void after_resize_applied(int width, int height) override {
    web_hooks.publish_resize_applied(width, height);
  }

  void after_present() override {
    web_hooks.publish_frame_rendered();
  }

  void shutdown_device() override {
    device_.shutdown();
  }

private:
  WebGPUDevice device_;
  WebTestHooks web_hooks;
};
} // namespace

namespace sdl_app {
SdlApp* create_app() {
  return new (std::nothrow) WebSdlApp();
}
} // namespace sdl_app
