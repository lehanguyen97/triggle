#include "platform/app_options.h"

#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace {

bool parse_positive_double(const char* value, double& out) {
  if (value == nullptr || value[0] == '\0' || std::isspace(static_cast<unsigned char>(value[0])) != 0) {
    return false;
  }
  char* end = nullptr;
  errno = 0;
  const double parsed = std::strtod(value, &end);
  if (errno != 0 || end != value + std::strlen(value) || !std::isfinite(parsed) || parsed <= 0.0) {
    return false;
  }
  out = parsed;
  return true;
}

#ifndef __EMSCRIPTEN__
bool parse_test_size(const char* value, TestSize& size) {
  const char* end = value + std::strlen(value);
  uint64_t width = 0;
  const std::from_chars_result width_result = std::from_chars(value, end, width);
  if (value == end || width_result.ec != std::errc{} || width_result.ptr == value || width_result.ptr >= end ||
    *width_result.ptr != 'x') {
    return false;
  }
  const char* height_begin = width_result.ptr + 1;
  uint64_t height = 0;
  const std::from_chars_result height_result = std::from_chars(height_begin, end, height);
  if (height_begin == end || height_result.ec != std::errc{} || height_result.ptr != end || width == 0 || height == 0 ||
    width > UINT32_MAX || height > UINT32_MAX) {
    return false;
  }
  size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
  return true;
}

bool parse_test_sizes(const char* value, std::vector<TestSize>& sizes) {
  const std::string text(value);
  size_t start = 0;
  while (start <= text.size()) {
    const size_t comma = text.find(',', start);
    const std::string token = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    TestSize size;
    if (token.empty() || !parse_test_size(token.c_str(), size)) {
      return false;
    }
    sizes.push_back(size);
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
  return !sizes.empty();
}
#endif

} // namespace

bool parse_app_options(int argc, char* argv[], AppOptions& options, std::string& error) {
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--frames") == 0) {
      if (index + 1 >= argc) {
        error = "--frames requires a non-negative integer";
        return false;
      }
      const char* value = argv[++index];
      const char* end = value + std::strlen(value);
      uint64_t parsed = 0;
      const std::from_chars_result result = std::from_chars(value, end, parsed);
      if (value == end || result.ec != std::errc{} || result.ptr != end) {
        error = "Invalid --frames value: " + std::string(value);
        return false;
      }
      options.frame_limit = parsed;
    } else if (std::strcmp(argv[index], "--max-fps") == 0) {
      if (index + 1 >= argc) {
        error = "--max-fps requires a positive number";
        return false;
      }
      const char* value = argv[++index];
      double parsed = 0.0;
      if (!parse_positive_double(value, parsed)) {
        error = "Invalid --max-fps value: " + std::string(value);
        return false;
      }
      options.max_fps = parsed;
#ifndef __EMSCRIPTEN__
    } else if (std::strcmp(argv[index], "--test-capture") == 0) {
      if (index + 1 >= argc) {
        error = "--test-capture requires a baseline stem";
        return false;
      }
      options.test_capture = true;
      options.test_stem = argv[++index];
    } else if (std::strcmp(argv[index], "--test-size") == 0) {
      if (index + 1 >= argc) {
        error = "--test-size requires a WxH value";
        return false;
      }
      TestSize parsed_size;
      if (!parse_test_size(argv[++index], parsed_size)) {
        error = "Invalid --test-size value: " + std::string(argv[index]);
        return false;
      }
      options.test_size = parsed_size;
    } else if (std::strcmp(argv[index], "--test-resize") == 0) {
      if (index + 1 >= argc) {
        error = "--test-resize requires a comma-separated WxH list";
        return false;
      }
      if (!parse_test_sizes(argv[++index], options.test_resize_steps)) {
        error = "Invalid --test-resize value: " + std::string(argv[index]);
        return false;
      }
    } else if (std::strcmp(argv[index], "--test-zero-resize") == 0) {
      options.test_zero_resize = true;
#endif
    } else {
      error = "Unknown option: " + std::string(argv[index]);
      return false;
    }
  }
#ifndef __EMSCRIPTEN__
  if (options.test_capture) {
    if (!options.test_size) {
      error = "--test-capture requires --test-size";
      return false;
    }
    if (!options.frame_limit) {
      error = "--test-capture requires --frames";
      return false;
    }
    options.test_initial_size = *options.test_size;
  } else if (!options.test_resize_steps.empty() || options.test_zero_resize) {
    error = "--test-resize and --test-zero-resize require --test-capture";
    return false;
  }
#endif
  return true;
}
