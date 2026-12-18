#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "platform/app_options.h"
#include "platform/offscreen_capture.h"
#include "rhi/rhi.h"

class TestCaptureDriver {
public:
  enum class Step {
    Continue,
    SetWindowSize,
    Suspend,
    Done,
  };

  explicit TestCaptureDriver(const AppOptions& options);

  bool encode_capture(rhi::Device& device, rhi::CommandBuffer& cmd, uint32_t width, uint32_t height);
  bool verify_capture(rhi::Device& device);
  void shutdown(rhi::Device& device);

  Step advance_after_frame(bool frame_rendered, uint64_t frame_iterations);

  const TestSize& pending_window_size() const;
  bool done() const;

private:
  std::string test_stem;
  std::vector<TestSize> test_resize_steps;
  TestSize test_initial_size{};
  std::optional<uint64_t> frame_limit;
  size_t test_resize_index = 0;
  bool test_zero_resize = false;
  bool test_zero_probe_done = false;
  bool test_recovery_pending = false;
  bool test_done = false;
  TestSize pending_size{};

  OffscreenCapture capture;
};
