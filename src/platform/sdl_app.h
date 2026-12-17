#pragma once

#include <SDL3/SDL.h>

#include "platform/app_log.h"
#include "platform/app_options.h"
#include "platform/triangle_renderer.h"

#include "rhi/rhi.h"

#include <cstdint>
#include <optional>

// Shared SDL3 callback-application composition: the frame gate, resize flow,
// event handling, and the backend-agnostic frame loop. Per-platform behavior
// (window creation, async readiness, the native capture plan, the web JS
// contract) lives in subclasses compiled per backend — sdl_app_native.cpp and
// sdl_app_web.cpp — selected by CMake exactly like rhi_vulkan/rhi_webgpu.
class SdlApp {
public:
  virtual ~SdlApp() = default;

  bool initialize(int argc, char* argv[]);
  SDL_AppResult iterate();
  SDL_AppResult handle_event(SDL_Event* event);
  void shutdown();

protected:
  enum class FrameResult { Rendered, Skipped, Failed };

  SdlApp(Device& device_ref, const char* device_tag_value, const RShaderBlob& shader_blob_value);

  // --- shared composition state, visible to platform subclasses ---
  Device& device;
  TriangleRenderer renderer;
  bool renderer_created = false;
  SDL_Window* window = nullptr;
  AppOptions options;
  bool resize_pending = false;
  uint64_t frame_iterations = 0;

  // --- platform seams; the defaults fit native builds ---
  // Called right after successful option parsing (native: capture driver).
  virtual void after_parse() {}
  // Creates the platform window plus any platform prerequisites (native:
  // the Vulkan loader). Logs its own failures and returns nullptr then.
  virtual SDL_Window* make_window() = 0;
  // Result reported when the frame limit is reached before the app finished
  // on its own (native: failure while the capture plan is incomplete).
  virtual SDL_AppResult frame_limit_result();
  // Called when device.state() reports RDeviceState::Failed (web: publish JS error).
  virtual void on_device_failed() {}
  // Called once per rendered frame right before window-size checks (web: poll JS resize).
  virtual void before_frame() {}
  // Fixed-step simulation hook invoked at 60 Hz from iterate().
  virtual void step_simulation(double fixed_dt) {
    (void)fixed_dt;
  }
  // Native verifies the just-submitted frame against the capture plan.
  virtual bool after_submit() {
    return true;
  }
  // Web publishes the per-frame JS lifecycle counters.
  virtual void after_present() {}
  // Web completes the JS resize handshake once a real size is applied.
  virtual void after_resize_applied(int width, int height) {
    (void)width;
    (void)height;
  }
  // Native advances the scripted capture plan after each rendered frame;
  // returning a result ends the frame with it.
  virtual std::optional<SDL_AppResult> after_frame(bool frame_rendered) {
    (void)frame_rendered;
    return std::nullopt;
  }
  // Shuts down the concrete backend device.
  virtual void shutdown_device() = 0;
  // Platform teardown between window destruction and quitting the video
  // subsystem (native: Vulkan loader unload).
  virtual void platform_shutdown() {}

  // --- shared flow helpers ---
  bool create_renderer();
  bool set_window_size(const TestSize& size);
  bool get_pixel_size(int& width, int& height) const;
  bool resize_to_pixels(int width, int height);
  bool log_device_rerr(const char* operation, RErr result) const;
  FrameResult render_frame();

private:
  const char* device_tag = nullptr;
  RShaderBlob shader_blob{};
  bool video_initialized = false;
  bool device_init_attempted = false;
  bool device_initialized = false;
  bool has_last_tick = false;
  uint64_t last_tick_ns = 0;
  double sim_accumulator = 0.0;
  double render_accumulator = 0.0;
};

namespace sdl_app {

// Default on-screen window size: the web canvas is fixed to it, native
// windows prefer --test-size when the capture plan supplies one.
inline constexpr int WINDOW_WIDTH = 800;
inline constexpr int WINDOW_HEIGHT = 600;

// Implemented by the per-platform composition file (sdl_app_native.cpp /
// sdl_app_web.cpp); CMake links exactly one. Returns null only on
// allocation failure.
SdlApp* create_app();

} // namespace sdl_app
