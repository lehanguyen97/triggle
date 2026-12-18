#include "platform/sdl_app.h"

#include "platform/app_events.h"

#include <string>
#include <string_view>

namespace {
constexpr double FIXED_DT = 1.0 / 60.0;
constexpr double MAX_DT = 0.1;
constexpr double RENDER_PACE_TOLERANCE = 0.001;
constexpr double NS_TO_SECONDS = 1e-9;
} // namespace

SdlApp::SdlApp(const char* device_tag_value) : device_tag(device_tag_value) {}

bool SdlApp::initialize(int argc, char* argv[]) {
  std::string parse_error;
  if (!parse_app_options(argc, argv, options, parse_error)) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", parse_error.c_str());
    return false;
  }
  after_parse();
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    return app_log::log_sdl_failure("SDL_Init(SDL_INIT_VIDEO)");
  }
  video_initialized = true;

  window = make_window();
  if (!window) {
    return false;
  }

  rhi::DeviceDesc desc{};
#ifndef NDEBUG
  desc.enable_validation = true;
#else
  desc.enable_validation = false;
#endif
  configure_device_desc(desc);
  boot_failed = false;
  boot_error = rhi::Error::Ok;
  boot_error_message.clear();

  bootstrap = rhi::create_device_async(
    desc,
    [this](std::unique_ptr<rhi::Device> ready_device) { device = std::move(ready_device); },
    [this](rhi::Error err, std::string_view message) {
      boot_failed = true;
      boot_error = err;
      boot_error_message.assign(message.data(), message.size());
    });

  if (boot_failed) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s initialization failed (%d): %s", device_tag,
      static_cast<int32_t>(boot_error), boot_error_message.c_str());
    on_device_failed();
    return false;
  }
  if (device) {
    return finish_boot();
  }
  return true;
}

SDL_AppResult SdlApp::iterate() {
  return (this->*tick_fn)();
}

SDL_AppResult SdlApp::tick_boot() {
  if (bootstrap) {
    rhi::poll_bootstrap(bootstrap);
  }
  if (boot_failed) {
    if (bootstrap) {
      rhi::destroy_bootstrap(bootstrap);
      bootstrap = nullptr;
    }
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s initialization failed (%d): %s", device_tag,
      static_cast<int32_t>(boot_error), boot_error_message.c_str());
    on_device_failed();
    return SDL_APP_FAILURE;
  }
  if (!device) {
    return SDL_APP_CONTINUE;
  }
  if (!finish_boot()) {
    return SDL_APP_FAILURE;
  }
  return SDL_APP_CONTINUE;
}

bool SdlApp::finish_boot() {
  if (bootstrap) {
    rhi::destroy_bootstrap(bootstrap);
    bootstrap = nullptr;
  }

  surface = device->create_surface(window);
  if (!surface) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s::create_surface failed", device_tag);
    return false;
  }
  if (!renderer.create(*device, device->surface_format(surface))) {
    return false;
  }

  // Flip the frame loop pointer once boot succeeds so tick_frame runs without readiness guards.
  tick_fn = &SdlApp::tick_frame;
  return true;
}

SDL_AppResult SdlApp::tick_frame() {
  device->tick();

  if (options.frame_limit && frame_iterations >= *options.frame_limit) {
    return frame_limit_result();
  }

  const uint64_t now_ns = SDL_GetTicksNS();
  const bool first_tick = !has_last_tick;
  double dt = 0.0;
  if (!first_tick && now_ns >= last_tick_ns) {
    dt = static_cast<double>(now_ns - last_tick_ns) * NS_TO_SECONDS;
    if (dt > MAX_DT) {
      dt = MAX_DT;
    }
  }
  has_last_tick = true;
  last_tick_ns = now_ns;

  sim_accumulator += dt;
  while (sim_accumulator >= FIXED_DT) {
    step_simulation(FIXED_DT);
    sim_accumulator -= FIXED_DT;
  }

  if (options.max_fps > 0.0 && !first_tick) {
    const double min_frame = 1.0 / options.max_fps;
    render_accumulator += dt;
    if (render_accumulator < min_frame - RENDER_PACE_TOLERANCE) {
      return SDL_APP_CONTINUE;
    }
    render_accumulator -= min_frame;
    if (render_accumulator < 0.0) {
      render_accumulator = 0.0;
    }
    if (render_accumulator > min_frame) {
      render_accumulator = min_frame;
    }
  }

  ++frame_iterations;
  before_frame();

  int width = 0;
  int height = 0;
  if (!get_pixel_size(width, height)) {
    return SDL_APP_FAILURE;
  }
  const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
  if ((flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0) {
    resize_pending = true;
    return resize_to_pixels(0, 0) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
  }
  if (width <= 0 || height <= 0) {
    resize_pending = true;
    return resize_to_pixels(0, 0) ? SDL_APP_CONTINUE : SDL_APP_FAILURE;
  }
  if (resize_pending && !resize_to_pixels(width, height)) {
    return SDL_APP_FAILURE;
  }

  const FrameResult frame_result = render_frame();
  if (frame_result == FrameResult::Failed) {
    return SDL_APP_FAILURE;
  }
  if (const std::optional<SDL_AppResult> step_result = after_frame(frame_result == FrameResult::Rendered)) {
    return *step_result;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SdlApp::handle_event(SDL_Event* event) {
  if (!event) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_AppEvent received a null event");
    return SDL_APP_FAILURE;
  }
  if (app_events::translate_window_event(*event, resize_pending) == app_events::WindowEventResult::Quit) {
    return SDL_APP_SUCCESS;
  }
  return SDL_APP_CONTINUE;
}

void SdlApp::shutdown() {
  if (bootstrap) {
    rhi::destroy_bootstrap(bootstrap);
    bootstrap = nullptr;
  }
  if (device) {
    before_device_destroy();
    renderer.destroy(*device);
    if (surface) {
      device->destroy(surface);
      surface = {};
    }
    device.reset();
  }
  if (window) {
    SDL_DestroyWindow(window);
    window = nullptr;
  }
  platform_shutdown();
  if (video_initialized) {
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    video_initialized = false;
  }
  tick_fn = &SdlApp::tick_boot;
  has_last_tick = false;
  last_tick_ns = 0;
  sim_accumulator = 0.0;
  render_accumulator = 0.0;
}

bool SdlApp::set_window_size(const TestSize& size) {
  if (!SDL_SetWindowSize(window, static_cast<int>(size.width), static_cast<int>(size.height))) {
    return app_log::log_sdl_failure("SDL_SetWindowSize");
  }
  resize_pending = true;
  return true;
}

bool SdlApp::get_pixel_size(int& width, int& height) const {
  if (!SDL_GetWindowSizeInPixels(window, &width, &height)) {
    return app_log::log_sdl_failure("SDL_GetWindowSizeInPixels");
  }
  return true;
}

bool SdlApp::resize_to_pixels(int width, int height) {
  const bool positive_size = width > 0 && height > 0;
  const uint32_t resize_width = positive_size ? static_cast<uint32_t>(width) : 0;
  const uint32_t resize_height = positive_size ? static_cast<uint32_t>(height) : 0;
  if (!log_device_error("::resize_surface", device->resize_surface(surface, resize_width, resize_height))) {
    return false;
  }
  resize_pending = !positive_size;
  if (positive_size) {
    after_resize_applied(width, height);
  }
  return true;
}

bool SdlApp::log_device_error(const char* operation, rhi::Error result) const {
  if (result == rhi::Error::Ok) {
    return true;
  }
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s%s failed: %d", device_tag, operation, static_cast<int32_t>(result));
  return false;
}

SdlApp::FrameResult SdlApp::render_frame() {
  rhi::CommandBuffer* cmd = device->acquire_command_buffer();
  if (!cmd) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "acquire_command_buffer failed");
    return FrameResult::Failed;
  }

  const rhi::SwapchainImage swapchain = cmd->acquire_swapchain(surface);
  if (!swapchain) {
    if (!log_device_error("::cancel", device->cancel(cmd))) {
      return FrameResult::Failed;
    }
    int width = 0;
    int height = 0;
    if (!get_pixel_size(width, height)) {
      return FrameResult::Failed;
    }
    if (!resize_to_pixels(width, height)) {
      return FrameResult::Failed;
    }
    return FrameResult::Skipped;
  }

  renderer.record_frame(*cmd, swapchain.texture);
  if (!before_submit(*cmd, swapchain)) {
    (void)device->cancel(cmd);
    return FrameResult::Failed;
  }
  const rhi::Fence fence = device->submit(cmd);
  if (!fence) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s::submit failed", device_tag);
    return FrameResult::Failed;
  }
  const bool post_ok = after_submit();
  device->release(fence);
  if (!post_ok) {
    return FrameResult::Failed;
  }
  after_present();
  return FrameResult::Rendered;
}

SDL_AppResult SdlApp::frame_limit_result() {
  return SDL_APP_SUCCESS;
}
