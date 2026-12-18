#pragma once

#include <SDL3/SDL.h>

#include "platform/app_log.h"
#include "platform/app_options.h"
#include "platform/triangle_renderer.h"
#include "rhi/rhi.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class SdlApp {
public:
  virtual ~SdlApp() = default;

  bool initialize(int argc, char* argv[]);
  SDL_AppResult iterate();
  SDL_AppResult handle_event(SDL_Event* event);
  void shutdown();

protected:
  enum class FrameResult { Rendered, Skipped, Failed };

  explicit SdlApp(const char* device_tag_value);

  std::unique_ptr<rhi::Device> device;
  rhi::Surface surface{};
  TriangleRenderer renderer;
  SDL_Window* window = nullptr;
  AppOptions options;
  bool resize_pending = false;
  uint64_t frame_iterations = 0;

  virtual void after_parse() {}
  virtual SDL_Window* make_window() = 0;
  virtual void configure_device_desc(rhi::DeviceDesc& desc) {
    (void)desc;
  }
  virtual SDL_AppResult frame_limit_result();
  virtual void on_device_failed() {}
  virtual void before_frame() {}
  virtual void step_simulation(double fixed_dt) {
    (void)fixed_dt;
  }
  virtual bool before_submit(rhi::CommandBuffer& cmd, const rhi::SwapchainImage& swapchain) {
    (void)cmd;
    (void)swapchain;
    return true;
  }
  virtual bool after_submit() {
    return true;
  }
  virtual void after_present() {}
  virtual void after_resize_applied(int width, int height) {
    (void)width;
    (void)height;
  }
  virtual std::optional<SDL_AppResult> after_frame(bool frame_rendered) {
    (void)frame_rendered;
    return std::nullopt;
  }
  virtual void before_device_destroy() {}
  virtual void platform_shutdown() {}

  bool set_window_size(const TestSize& size);
  bool get_pixel_size(int& width, int& height) const;
  bool resize_to_pixels(int width, int height);
  bool log_device_error(const char* operation, rhi::Error result) const;
  FrameResult render_frame();

private:
  SDL_AppResult tick_boot();
  SDL_AppResult tick_frame();
  bool finish_boot();

  SDL_AppResult (SdlApp::*tick_fn)() = &SdlApp::tick_boot;
  const char* device_tag = nullptr;
  rhi::Bootstrap* bootstrap = nullptr;
  bool boot_failed = false;
  rhi::Error boot_error = rhi::Error::Ok;
  std::string boot_error_message;
  bool video_initialized = false;
  bool has_last_tick = false;
  uint64_t last_tick_ns = 0;
  double sim_accumulator = 0.0;
  double render_accumulator = 0.0;
};

namespace sdl_app {

inline constexpr int WINDOW_WIDTH = 800;
inline constexpr int WINDOW_HEIGHT = 600;

SdlApp* create_app();

} // namespace sdl_app
