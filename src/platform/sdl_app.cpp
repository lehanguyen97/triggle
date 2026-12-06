#include "platform/sdl_app.h"

#include "platform/app_events.h"

#include <string>

// Shared SdlApp method bodies: the backend-agnostic frame gate, resize flow,
// event handling, and acquire/submit/present sequence. Platform forks live in
// the seams implemented by sdl_app_native.cpp and sdl_app_web.cpp.

SdlApp::SdlApp(Device& device_ref, const char* device_tag_value, const RShaderBlob& shader_blob_value)
    : device(device_ref), device_tag(device_tag_value), shader_blob(shader_blob_value) {}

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

  device_init_attempted = true;
  if (!log_device_rerr("::init", device.init(window))) {
    return false;
  }
  device_initialized = true;
  return after_device_init();
}

SDL_AppResult SdlApp::iterate() {
  if (options.frame_limit && frame_iterations >= *options.frame_limit) {
    return frame_limit_result();
  }
  ++frame_iterations;
  if (const std::optional<SDL_AppResult> settled = device_settled()) {
    return *settled;
  }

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
  if (device_initialized) {
    renderer.destroy(device);
    device_initialized = false;
  }
  if (device_init_attempted) {
    shutdown_device();
    device_init_attempted = false;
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
}

bool SdlApp::create_renderer() {
  if (!renderer.create(device, shader_blob)) {
    return false;
  }
  renderer_created = true;
  return true;
}

bool SdlApp::set_window_size(const TestSize& size) {
  if (!SDL_SetWindowSize(window, static_cast<int>(size.width), static_cast<int>(size.height))) {
    return app_log::log_sdl_failure("SDL_SetWindowSize");
  }
  // Mirror the resize event so the next iteration takes the pending path.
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
  if (!log_device_rerr("::resize", device.resize(resize_width, resize_height))) {
    return false;
  }
  resize_pending = !positive_size;
  if (positive_size) {
    after_resize_applied(width, height);
  }
  return true;
}

bool SdlApp::log_device_rerr(const char* operation, RErr result) const {
  if (result == RErr::Ok) {
    return true;
  }
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s%s failed: %d", device_tag, operation, static_cast<int32_t>(result));
  return false;
}

SdlApp::FrameResult SdlApp::render_frame() {
  Cmd* cmd = device.acquire_cmd();
  if (!cmd) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "acquire_cmd failed");
    return FrameResult::Failed;
  }

  RHandle swapchain = 0;
  if (!device.acquire_swapchain(&swapchain)) {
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

  renderer.record_frame(*cmd, swapchain);
  if (!log_device_rerr("::submit", device.submit(cmd))) {
    return FrameResult::Failed;
  }
  if (!after_submit()) {
    return FrameResult::Failed;
  }
  if (!log_device_rerr("::present", device.present())) {
    return FrameResult::Failed;
  }
  after_present();
  return FrameResult::Rendered;
}

SDL_AppResult SdlApp::frame_limit_result() {
  return SDL_APP_SUCCESS;
}

std::optional<SDL_AppResult> SdlApp::device_settled() {
  return std::nullopt;
}
