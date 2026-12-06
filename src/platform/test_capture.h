#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "platform/app_options.h"

class VulkanDevice;

// Drives the scripted --test-capture plan on native builds: per-frame
// baseline verification plus the resize/zero-size step machine from
// --test-resize/--test-zero-resize. The driver owns the plan state and
// returns window/resize intents; the caller applies them to the SDL window
// and the device resize flow. Requires options with test_capture=true
// (parse_app_options guarantees frame_limit is engaged in that case).
class TestCaptureDriver {
public:
  enum class Step {
    Continue,      // nothing to do for this frame
    SetWindowSize, // apply pending_window_size(), then re-run the resize flow
    Suspend,       // drive device resize(0,0); recovery comes via the pending flow
    Done,          // plan complete; the app should exit with success
  };

  explicit TestCaptureDriver(const AppOptions& options);

  // Captures and baseline-checks the just-submitted frame; logs and returns
  // false on any failure.
  bool capture_frame(VulkanDevice& device) const;

  // Advances the plan after each frame. Only rendered frames advance;
  // skipped or failed frames return Continue.
  Step advance_after_frame(bool frame_rendered, uint64_t frame_iterations);

  // The size to apply for the latest SetWindowSize step.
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
};
