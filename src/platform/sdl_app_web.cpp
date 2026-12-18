#include "platform/sdl_app.h"

#include "platform/offscreen_capture.h"
#include "platform/web_test_hooks.h"

#include <cstdint>
#include <new>
#include <string_view>
#include <vector>

namespace {

class WebSdlApp final : public SdlApp {
public:
  WebSdlApp() : SdlApp("WebGPUDevice") {}

protected:
  void after_parse() override {
    web_hooks.initialize();
  }

  SDL_Window* make_window() override {
    SDL_Window* created =
      SDL_CreateWindow("Triggle", sdl_app::WINDOW_WIDTH, sdl_app::WINDOW_HEIGHT, SDL_WINDOW_RESIZABLE);
    if (!created) {
      app_log::log_sdl_failure("SDL_CreateWindow");
    }
    return created;
  }

  void configure_device_desc(rhi::DeviceDesc& desc) override {
    desc.on_error = [this](rhi::Error, std::string_view message) { web_hooks.publish_device_error(message); };
  }

  void on_device_failed() override {
    web_hooks.publish_webgpu_init_failure();
  }

  void before_frame() override {
    web_hooks.poll_resize_request(window, resize_pending);
    if (capture.has_pending()) {
      std::vector<uint8_t> rgba;
      uint32_t width = 0;
      uint32_t height = 0;
      const rhi::ReadbackStatus status = capture.poll(*device, rgba, width, height);
      if (status == rhi::ReadbackStatus::Ready) {
        web_hooks.publish_readback_ok(rgba, width, height);
      } else if (status == rhi::ReadbackStatus::Failed || status == rhi::ReadbackStatus::BadHandle) {
        web_hooks.publish_readback_error(-2, "offscreen readback failed");
      }
    }
  }

  bool before_submit(rhi::CommandBuffer& cmd, const rhi::SwapchainImage& swapchain) override {
    if (!capture.has_pending() && web_hooks.consume_capture_request()) {
      if (!capture.encode(*device, cmd, swapchain.width, swapchain.height)) {
        web_hooks.publish_readback_error(-2, "offscreen capture encode failed");
      }
    }
    return true;
  }

  void after_resize_applied(int width, int height) override {
    web_hooks.publish_resize_applied(width, height);
  }

  void after_present() override {
    web_hooks.publish_frame_rendered();
  }

  void before_device_destroy() override {
    if (device) {
      capture.shutdown(*device);
    }
  }

private:
  WebTestHooks web_hooks;
  OffscreenCapture capture;
};

} // namespace

namespace sdl_app {
SdlApp* create_app() {
  return new (std::nothrow) WebSdlApp();
}
} // namespace sdl_app
