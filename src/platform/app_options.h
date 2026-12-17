#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// WxH window/test size in pixels.
struct TestSize {
  uint32_t width{0};
  uint32_t height{0};
};

// Command-line options for the SDL application. The test-capture plan fields
// are only parsed on native builds; on web builds the --test-* flags are
// rejected as unknown options and these fields stay at defaults.
struct AppOptions {
  std::optional<uint64_t> frame_limit;
  double max_fps = 0.0; // 0 disables pacing (runs at display/rAF rate)
  bool test_capture = false;
  std::string test_stem;
  std::optional<TestSize> test_size;
  TestSize test_initial_size{};
  std::vector<TestSize> test_resize_steps;
  bool test_zero_resize = false;
};

// Parses argv into `options`. On failure returns false and fills `error`
// with the message the caller should log. Pure: no SDL, no global state.
bool parse_app_options(int argc, char* argv[], AppOptions& options, std::string& error);
