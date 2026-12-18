#include "platform/test_capture.h"

#include "pixel_baseline.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace {
constexpr uint64_t READBACK_TIMEOUT_MS = 5000;
} // namespace

TestCaptureDriver::TestCaptureDriver(const AppOptions& options)
    : test_stem(options.test_stem), test_resize_steps(options.test_resize_steps),
      test_initial_size(options.test_initial_size), frame_limit(options.frame_limit),
      test_zero_resize(options.test_zero_resize) {}

bool TestCaptureDriver::encode_capture(rhi::Device& device, rhi::CommandBuffer& cmd, uint32_t width, uint32_t height) {
  return capture.encode(device, cmd, width, height);
}

bool TestCaptureDriver::verify_capture(rhi::Device& device) {
  if (!capture.has_pending()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "verify_capture called without pending readback");
    return false;
  }

  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  const uint64_t deadline_ms = SDL_GetTicks() + READBACK_TIMEOUT_MS;
  for (;;) {
    device.tick();
    const rhi::ReadbackStatus status = capture.poll(device, pixels, width, height);
    switch (status) {
    case rhi::ReadbackStatus::Ready:
      break;
    case rhi::ReadbackStatus::Pending:
      if (SDL_GetTicks() >= deadline_ms) {
        capture.shutdown(device);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture '%s': readback timed out", test_stem.c_str());
        return false;
      }
      SDL_Delay(1);
      continue;
    case rhi::ReadbackStatus::Failed:
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture '%s': readback failed", test_stem.c_str());
      return false;
    case rhi::ReadbackStatus::BadHandle:
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture '%s': invalid readback handle", test_stem.c_str());
      return false;
    }
    break;
  }

  const pixel_baseline::Frame frame =
    pixel_baseline::normalize_frame(pixels.data(), width, height, width * 4u, /*is_bgra=*/false);
  const pixel_baseline::CheckResult result =
    pixel_baseline::check_frame(test_stem, frame, pixel_baseline::mode_from_environment());
  if (!result.ok) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "test capture '%s': %s", test_stem.c_str(), result.message.c_str());
    return false;
  }
  SDL_Log("test capture '%s': %s", test_stem.c_str(), result.message.empty() ? "ok" : result.message.c_str());
  return true;
}

void TestCaptureDriver::shutdown(rhi::Device& device) {
  capture.shutdown(device);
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
