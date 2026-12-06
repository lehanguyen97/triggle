#pragma once

#include "platform/triangle_scene.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifndef TRIGGLE_TEST_BASELINE_DIR
#define TRIGGLE_TEST_BASELINE_DIR "tests/baselines"
#endif

#ifndef TRIGGLE_TEST_ARTIFACT_DIR
#define TRIGGLE_TEST_ARTIFACT_DIR "test_artifacts"
#endif

// GoogleTest-free helpers shared by the Vulkan pixel tests: normalize a
// backend readback to tight RGBA8 top-down rows, hash it, and compare or
// update the four-token baseline file. Tests turn the returned message into a
// GoogleTest failure themselves.
namespace pixel_baseline {

inline constexpr const char* FORMAT_TOKEN = "rgba8_srgb";
inline constexpr uint32_t BLANK_SAMPLE_STRIDE = 8;
inline constexpr int BLANK_CHANNEL_TOLERANCE = 10;

struct Frame {
  uint32_t width{0};
  uint32_t height{0};
  std::vector<uint8_t> rgba; // tight RGBA8 sRGB bytes, top-down rows
};

enum class Mode { Compare, Update };

struct Baseline {
  uint32_t width{0};
  uint32_t height{0};
  std::string format;
  std::string hash;
};

struct CheckResult {
  bool ok{true};
  std::string message;
};

inline Mode mode_from_environment() {
  const char* value = std::getenv("TRIGGLE_UPDATE_BASELINES");
  return value != nullptr && value[0] != '\0' ? Mode::Update : Mode::Compare;
}

inline Frame normalize_frame(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t row_pitch,
  bool source_is_bgra) {
  Frame frame;
  frame.width = width;
  frame.height = height;
  const size_t row_bytes = static_cast<size_t>(width) * 4;
  frame.rgba.resize(row_bytes * height);

  for (uint32_t y = 0; y < height; ++y) {
    // Swapchain rows are bottom-up; flip to natural top-down image order.
    const uint32_t source_y = height - 1 - y;
    const size_t source_row = static_cast<size_t>(source_y) * row_pitch;
    const size_t destination_row = static_cast<size_t>(y) * row_bytes;
    if (!source_is_bgra) {
      std::copy_n(pixels + source_row, row_bytes, frame.rgba.begin() + static_cast<std::ptrdiff_t>(destination_row));
      continue;
    }
    for (uint32_t x = 0; x < width; ++x) {
      const size_t source = source_row + static_cast<size_t>(x) * 4;
      const size_t destination = destination_row + static_cast<size_t>(x) * 4;
      frame.rgba[destination] = pixels[source + 2];
      frame.rgba[destination + 1] = pixels[source + 1];
      frame.rgba[destination + 2] = pixels[source];
      frame.rgba[destination + 3] = pixels[source + 3];
    }
  }
  return frame;
}

inline uint64_t fnv1a_64(const uint8_t* data, size_t size) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (size_t index = 0; index < size; ++index) {
    hash ^= data[index];
    hash *= 0x100000001b3ULL;
  }
  return hash;
}

inline std::string hash_hex(const Frame& frame) {
  const uint64_t hash = fnv1a_64(frame.rgba.data(), frame.rgba.size());
  std::ostringstream stream;
  stream << std::hex << std::setw(16) << std::setfill('0') << hash;
  return stream.str();
}

inline bool is_blank(const Frame& frame) {
  size_t sampled = 0;
  size_t non_clear = 0;
  for (uint32_t y = 0; y < frame.height; y += BLANK_SAMPLE_STRIDE) {
    for (uint32_t x = 0; x < frame.width; x += BLANK_SAMPLE_STRIDE) {
      const size_t offset = (static_cast<size_t>(y) * frame.width + x) * 4;
      ++sampled;
      const bool differs = std::abs(static_cast<int>(frame.rgba[offset]) -
                             static_cast<int>(triangle_scene::CLEAR_COLOR_RGBA8[0])) > BLANK_CHANNEL_TOLERANCE ||
        std::abs(static_cast<int>(frame.rgba[offset + 1]) - static_cast<int>(triangle_scene::CLEAR_COLOR_RGBA8[1])) >
          BLANK_CHANNEL_TOLERANCE ||
        std::abs(static_cast<int>(frame.rgba[offset + 2]) - static_cast<int>(triangle_scene::CLEAR_COLOR_RGBA8[2])) >
          BLANK_CHANNEL_TOLERANCE;
      if (differs) {
        ++non_clear;
      }
    }
  }
  return sampled == 0 || non_clear * 100 < sampled;
}

inline std::filesystem::path baseline_path(const std::string& stem, const Frame& frame) {
  return std::filesystem::path(TRIGGLE_TEST_BASELINE_DIR) /
    (stem + "_" + std::to_string(frame.width) + "x" + std::to_string(frame.height) + ".txt");
}

inline std::filesystem::path artifact_path(const std::string& stem, const Frame& frame) {
  return std::filesystem::path(TRIGGLE_TEST_ARTIFACT_DIR) /
    (stem + "_" + std::to_string(frame.width) + "x" + std::to_string(frame.height) + ".ppm");
}

inline bool read_baseline(const std::filesystem::path& path, Baseline& baseline, std::string& error) {
  std::ifstream file(path);
  if (!file) {
    error = "cannot open baseline " + path.string();
    return false;
  }
  Baseline parsed;
  if (!(file >> parsed.width >> parsed.height >> parsed.format >> parsed.hash)) {
    error = "malformed baseline " + path.string();
    return false;
  }
  baseline = parsed;
  return true;
}

inline bool write_baseline(const std::filesystem::path& path, const Frame& frame, const std::string& hash,
  std::string& error) {
  std::error_code code;
  std::filesystem::create_directories(path.parent_path(), code);
  std::ofstream file(path, std::ios::trunc);
  if (!file) {
    error = "cannot write baseline " + path.string();
    return false;
  }
  file << frame.width << ' ' << frame.height << ' ' << FORMAT_TOKEN << ' ' << hash << '\n';
  if (!file) {
    error = "failed writing baseline " + path.string();
    return false;
  }
  return true;
}

inline bool write_ppm(const std::filesystem::path& path, const Frame& frame, std::string& error) {
  std::error_code code;
  std::filesystem::create_directories(path.parent_path(), code);
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    error = "cannot write artifact " + path.string();
    return false;
  }
  file << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
  for (uint32_t y = 0; y < frame.height; ++y) {
    const size_t row = static_cast<size_t>(y) * frame.width * 4;
    for (uint32_t x = 0; x < frame.width; ++x) {
      const size_t offset = row + static_cast<size_t>(x) * 4;
      const char rgb[3] = {
        static_cast<char>(frame.rgba[offset]),
        static_cast<char>(frame.rgba[offset + 1]),
        static_cast<char>(frame.rgba[offset + 2]),
      };
      file.write(rgb, 3);
    }
  }
  if (!file) {
    error = "failed writing artifact " + path.string();
    return false;
  }
  return true;
}

inline CheckResult check_frame(const std::string& stem, const Frame& frame, Mode mode) {
  CheckResult result;
  if (frame.width == 0 || frame.height == 0 ||
    frame.rgba.size() != static_cast<size_t>(frame.width) * frame.height * 4) {
    result.ok = false;
    result.message = "invalid normalized frame geometry";
    return result;
  }
  if (is_blank(frame)) {
    result.ok = false;
    result.message = "readback appears blank (less than 1% of sampled pixels differ from the clear color)";
    return result;
  }

  const std::filesystem::path baseline_file = baseline_path(stem, frame);
  const std::filesystem::path artifact_file = artifact_path(stem, frame);
  const std::string actual_hash = hash_hex(frame);

  if (mode == Mode::Update) {
    std::string error;
    if (!write_baseline(baseline_file, frame, actual_hash, error) || !write_ppm(artifact_file, frame, error)) {
      result.ok = false;
      result.message = error;
      return result;
    }
    result.message =
      "updated baseline " + baseline_file.string() + " (" + actual_hash + ") and artifact " + artifact_file.string();
    std::cout << result.message << '\n';
    return result;
  }

  Baseline baseline;
  std::string error;
  if (!read_baseline(baseline_file, baseline, error)) {
    std::string artifact_error;
    write_ppm(artifact_file, frame, artifact_error);
    result.ok = false;
    result.message = error + "; run with TRIGGLE_UPDATE_BASELINES=1 and inspect " + artifact_file.string();
    return result;
  }
  if (baseline.width != frame.width || baseline.height != frame.height) {
    std::string artifact_error;
    write_ppm(artifact_file, frame, artifact_error);
    result.ok = false;
    result.message = "baseline " + baseline_file.string() + " is " + std::to_string(baseline.width) + "x" +
      std::to_string(baseline.height) + ", frame is " + std::to_string(frame.width) + "x" +
      std::to_string(frame.height);
    return result;
  }
  if (baseline.format != FORMAT_TOKEN) {
    std::string artifact_error;
    write_ppm(artifact_file, frame, artifact_error);
    result.ok = false;
    result.message =
      "baseline " + baseline_file.string() + " format '" + baseline.format + "', expected '" + FORMAT_TOKEN + "'";
    return result;
  }
  if (baseline.hash != actual_hash) {
    std::string artifact_error;
    write_ppm(artifact_file, frame, artifact_error);
    result.ok = false;
    result.message = "hash mismatch for " + baseline_file.string() + ": expected " + baseline.hash + ", actual " +
      actual_hash + " (artifact " + artifact_file.string() + ")";
    if (!artifact_error.empty()) {
      result.message += "; " + artifact_error;
    }
    return result;
  }
  return result;
}

} // namespace pixel_baseline
