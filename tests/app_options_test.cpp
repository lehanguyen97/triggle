#include <gtest/gtest.h>

#include "platform/app_options.h"

#include <string>
#include <vector>

namespace {

bool run_parse(std::vector<std::string> args, AppOptions& options, std::string& error) {
  std::vector<char*> argv;
  argv.reserve(args.size());
  for (std::string& arg : args) {
    argv.push_back(arg.data());
  }
  return parse_app_options(static_cast<int>(argv.size()), argv.data(), options, error);
}

} // namespace

TEST(app_options_test, max_fps_defaults_to_uncapped) {
  AppOptions options;
  std::string error;
  ASSERT_TRUE(run_parse({"triggle"}, options, error)) << error;
  EXPECT_DOUBLE_EQ(options.max_fps, 0.0);
  EXPECT_FALSE(options.frame_limit.has_value());
}

TEST(app_options_test, max_fps_accepts_positive_numbers) {
  AppOptions options;
  std::string error;
  ASSERT_TRUE(run_parse({"triggle", "--max-fps", "60"}, options, error)) << error;
  EXPECT_DOUBLE_EQ(options.max_fps, 60.0);

  options = {};
  ASSERT_TRUE(run_parse({"triggle", "--max-fps", "29.97", "--frames", "5"}, options, error)) << error;
  EXPECT_DOUBLE_EQ(options.max_fps, 29.97);
  ASSERT_TRUE(options.frame_limit.has_value());
  EXPECT_EQ(*options.frame_limit, 5u);
}

TEST(app_options_test, max_fps_rejects_invalid_values) {
  const std::vector<std::vector<std::string>> invalid_cases = {
    {"triggle", "--max-fps"},
    {"triggle", "--max-fps", "0"},
    {"triggle", "--max-fps", "-30"},
    {"triggle", "--max-fps", "nan"},
    {"triggle", "--max-fps", "inf"},
    {"triggle", "--max-fps", "60fps"},
    {"triggle", "--max-fps", " 60"},
    {"triggle", "--max-fps", ""},
  };
  for (const auto& args : invalid_cases) {
    AppOptions options;
    std::string error;
    EXPECT_FALSE(run_parse(args, options, error));
    EXPECT_FALSE(error.empty());
  }
}
