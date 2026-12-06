#include "platform/sdl_app.h"

#include "platform/test_capture.h"
#include "quad_layout.h"
#include "quad_spv.h"
#include "rhi/vulkan/vk_device.h"

#include <SDL3/SDL_vulkan.h>

#include <new>
#include <optional>

namespace {

// Native (Vulkan) composition: the scripted --test-capture plan, the Vulkan
// loader + test-size-aware window, immediate renderer creation after a
// synchronous device init, and the per-frame capture hook.
class NativeSdlApp final : public SdlApp {
public:
  NativeSdlApp()
      : SdlApp(device_, "VulkanDevice",
          RShaderBlob{QUAD_SPV, QUAD_SPV_SIZE, nullptr, 0, quad_shader::QUAD_VERTEX_ENTRY,
            quad_shader::QUAD_FRAGMENT_ENTRY}) {}

protected:
  void after_parse() override {
    if (options.test_capture) {
      test_driver.emplace(options);
    }
  }

  SDL_Window* make_window() override {
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
      app_log::log_sdl_failure("SDL_Vulkan_LoadLibrary");
      return nullptr;
    }
    vulkan_loader_loaded = true;

    const int window_width = options.test_size ? static_cast<int>(options.test_size->width) : sdl_app::WINDOW_WIDTH;
    const int window_height = options.test_size ? static_cast<int>(options.test_size->height) : sdl_app::WINDOW_HEIGHT;
    SDL_Window* created =
      SDL_CreateWindow("Triggle", window_width, window_height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!created) {
      app_log::log_sdl_failure("SDL_CreateWindow");
    }
    return created;
  }

  bool after_device_init() override {
    return create_renderer();
  }

  SDL_AppResult frame_limit_result() override {
    if (test_driver && !test_driver->done()) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture plan did not complete within %llu frames",
        static_cast<unsigned long long>(*options.frame_limit));
      return SDL_APP_FAILURE;
    }
    return SDL_APP_SUCCESS;
  }

  bool after_submit() override {
    return !test_driver || test_driver->capture_frame(device_);
  }

  std::optional<SDL_AppResult> after_frame(bool frame_rendered) override {
    if (!test_driver) {
      return std::nullopt;
    }
    switch (test_driver->advance_after_frame(frame_rendered, frame_iterations)) {
    case TestCaptureDriver::Step::SetWindowSize:
      if (!set_window_size(test_driver->pending_window_size())) {
        return SDL_APP_FAILURE;
      }
      return std::nullopt;
    case TestCaptureDriver::Step::Suspend:
      if (!resize_to_pixels(0, 0)) {
        return SDL_APP_FAILURE;
      }
      return std::nullopt;
    case TestCaptureDriver::Step::Done:
      return SDL_APP_SUCCESS;
    case TestCaptureDriver::Step::Continue:
      return std::nullopt;
    }
    return std::nullopt;
  }

  void shutdown_device() override {
    device_.shutdown();
  }

  void platform_shutdown() override {
    if (vulkan_loader_loaded) {
      SDL_Vulkan_UnloadLibrary();
      vulkan_loader_loaded = false;
    }
  }

private:
  VulkanDevice device_;
  std::optional<TestCaptureDriver> test_driver;
  bool vulkan_loader_loaded = false;
};

} // namespace

namespace sdl_app {
SdlApp* create_app() {
  return new (std::nothrow) NativeSdlApp();
}
} // namespace sdl_app
