#include "platform/test_capture.h"

#include "pixel_baseline.h"
#include "platform/app_log.h"
#include "rhi/vulkan/vk_device.h"

#include <SDL3/SDL.h>

TestCaptureDriver::TestCaptureDriver(const AppOptions& options)
    : test_stem(options.test_stem), test_resize_steps(options.test_resize_steps),
      test_initial_size(options.test_initial_size), frame_limit(options.frame_limit),
      test_zero_resize(options.test_zero_resize) {}

bool TestCaptureDriver::capture_frame(VulkanDevice& device) const {
  if (!device.supports_swapchain_readback()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "swapchain readback is unsupported");
    return false;
  }
  VulkanSwapchainReadback readback;
  if (!app_log::log_rerr("VulkanDevice::readback_swapchain", device.readback_swapchain(readback))) {
    return false;
  }
  const pixel_baseline::Frame frame = pixel_baseline::normalize_frame(readback.pixels.data(), readback.width,
    readback.height, readback.row_pitch, readback.format == VulkanReadbackFormat::Bgra8Srgb);
  const pixel_baseline::CheckResult result =
    pixel_baseline::check_frame(test_stem, frame, pixel_baseline::mode_from_environment());
  if (!result.ok) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture '%s': %s", test_stem.c_str(), result.message.c_str());
    return false;
  }
  SDL_Log("test capture '%s': %s", test_stem.c_str(), result.message.empty() ? "ok" : result.message.c_str());
  return true;
}

TestCaptureDriver::Step TestCaptureDriver::advance_after_frame(bool frame_rendered, uint64_t frame_iterations) {
  if (test_done) {
    return Step::Done;
  }
  if (!frame_rendered) {
    return Step::Continue;
  }
  if (test_resize_index < test_resize_steps.size()) {
    pending_size = test_resize_steps[test_resize_index++];
    return Step::SetWindowSize;
  }
  if (test_zero_resize && !test_zero_probe_done) {
    test_zero_probe_done = true;
    test_recovery_pending = true;
    // The app's zero-size path: resize(0,0) suspends the swapchain; the next
    // rendered frame recovers through the pending resize flow.
    SDL_Log("test capture '%s': driving resize(0,0), expecting recovery", test_stem.c_str());
    return Step::Suspend;
  }
  if (test_recovery_pending) {
    test_recovery_pending = false;
    pending_size = test_initial_size;
    return Step::SetWindowSize;
  }
  test_done = (test_resize_steps.empty() && !test_zero_resize) ? frame_iterations >= *frame_limit : true;
  if (!test_done) {
    return Step::Continue;
  }
  SDL_Log("test capture '%s' passed", test_stem.c_str());
  return Step::Done;
}

const TestSize& TestCaptureDriver::pending_window_size() const {
  return pending_size;
}

bool TestCaptureDriver::done() const {
  return test_done;
}
