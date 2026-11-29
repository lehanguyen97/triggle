#include <gtest/gtest.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "quad_spv.h"
#include "rhi/rhi.h"
#include "rhi/vulkan/vk_device.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>

struct VulkanDeviceTestAccess {
  static RErr readback_swapchain(VulkanDevice& device, VulkanSwapchainReadback& readback, bool& supported) {
    return device.readback_swapchain(readback, supported);
  }
};

namespace {

constexpr uint32_t WINDOW_WIDTH = 320;
constexpr uint32_t WINDOW_HEIGHT = 240;
constexpr float CLEAR_TOLERANCE = 2.0F / 255.0F;
constexpr float COLOR_TOLERANCE = 4.0F / 255.0F;

constexpr std::array<float, 4> CLEAR_COLOR{{0.02F, 0.02F, 0.04F, 1.0F}};
constexpr std::array<std::array<float, 4>, 3> VERTEX_COLORS{{
  {{1.0F, 0.0F, 0.0F, 1.0F}},
  {{0.0F, 1.0F, 0.0F, 1.0F}},
  {{0.0F, 0.0F, 1.0F, 1.0F}},
}};

struct NdcPosition {
  float x{0.0F};
  float y{0.0F};
};

struct SamplePoint {
  uint32_t x{0};
  uint32_t y{0};
};

constexpr std::array<NdcPosition, 3> VERTEX_POSITIONS{{
  {-0.75F, -0.5F},
  {0.75F, -0.5F},
  {0.0F, 0.75F},
}};

float linear_to_srgb(float value) {
  const float clamped = std::clamp(value, 0.0F, 1.0F);
  if (clamped <= 0.0031308F) {
    return clamped * 12.92F;
  }
  return 1.055F * std::pow(clamped, 1.0F / 2.4F) - 0.055F;
}

std::array<float, 4> encode_srgb(const std::array<float, 4>& linear_color) {
  std::array<float, 4> encoded{};
  for (size_t channel = 0; channel < 3; ++channel) {
    encoded[channel] = linear_to_srgb(linear_color[channel]);
  }
  encoded[3] = linear_color[3];
  return encoded;
}

std::array<float, 4> read_pixel(const VulkanSwapchainReadback& readback, const SamplePoint& point) {
  const auto* pixel = readback.pixels.data() + static_cast<size_t>(point.y) * readback.row_pitch +
    static_cast<size_t>(point.x) * sizeof(uint32_t);
  if (readback.format == VulkanReadbackFormat::Bgra8Srgb) {
    return {
      static_cast<float>(pixel[2]) / 255.0F,
      static_cast<float>(pixel[1]) / 255.0F,
      static_cast<float>(pixel[0]) / 255.0F,
      static_cast<float>(pixel[3]) / 255.0F,
    };
  }
  return {
    static_cast<float>(pixel[0]) / 255.0F,
    static_cast<float>(pixel[1]) / 255.0F,
    static_cast<float>(pixel[2]) / 255.0F,
    static_cast<float>(pixel[3]) / 255.0F,
  };
}

NdcPosition pixel_to_ndc(const VulkanSwapchainReadback& readback, const SamplePoint& point) {
  return {
    2.0F * (static_cast<float>(point.x) + 0.5F) / static_cast<float>(readback.width) - 1.0F,
    2.0F * (static_cast<float>(point.y) + 0.5F) / static_cast<float>(readback.height) - 1.0F,
  };
}

std::array<float, 3> barycentric_weights(const NdcPosition& position) {
  const NdcPosition& bottom_left = VERTEX_POSITIONS[0];
  const NdcPosition& bottom_right = VERTEX_POSITIONS[1];
  const NdcPosition& top = VERTEX_POSITIONS[2];
  const float denominator =
    (bottom_right.y - top.y) * (bottom_left.x - top.x) + (top.x - bottom_right.x) * (bottom_left.y - top.y);
  const float bottom_left_weight =
    ((bottom_right.y - top.y) * (position.x - top.x) + (top.x - bottom_right.x) * (position.y - top.y)) / denominator;
  const float bottom_right_weight =
    ((top.y - bottom_left.y) * (position.x - top.x) + (bottom_left.x - top.x) * (position.y - top.y)) / denominator;
  return {bottom_left_weight, bottom_right_weight, 1.0F - bottom_left_weight - bottom_right_weight};
}

std::array<float, 4> expected_triangle_color(const VulkanSwapchainReadback& readback, const SamplePoint& point) {
  const std::array<float, 3> weights = barycentric_weights(pixel_to_ndc(readback, point));
  std::array<float, 4> linear_color{};
  for (size_t vertex = 0; vertex < weights.size(); ++vertex) {
    for (size_t channel = 0; channel < linear_color.size(); ++channel) {
      linear_color[channel] += weights[vertex] * VERTEX_COLORS[vertex][channel];
    }
  }
  return encode_srgb(linear_color);
}

bool expect_rerr(const char* operation, RErr result) {
  EXPECT_EQ(result, RErr::Ok) << operation;
  return result == RErr::Ok;
}

class VulkanTriangleTest : public ::testing::Test {
protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    video_initialized_ = true;

    ASSERT_TRUE(SDL_Vulkan_LoadLibrary(nullptr)) << SDL_GetError();
    vulkan_loader_loaded_ = true;

    window_ = SDL_CreateWindow("rhi_vulkan_tests", static_cast<int>(WINDOW_WIDTH), static_cast<int>(WINDOW_HEIGHT),
      SDL_WINDOW_VULKAN);
    ASSERT_NE(window_, nullptr) << SDL_GetError();

    device_ = std::make_unique<VulkanDevice>();
    ASSERT_TRUE(expect_rerr("VulkanDevice::init", device_->init(window_)));
    ASSERT_TRUE(create_resources());
  }

  void TearDown() override {
    if (device_) {
      destroy_handle(global_group_, "global group");
      destroy_handle(pipeline_, "pipeline");
      destroy_handle(shader_, "shader");
      destroy_handle(index_buffer_, "index buffer");
      destroy_handle(vertex_buffer_, "vertex buffer");
      destroy_handle(global_uniform_buffer_, "global uniform buffer");
      device_.reset();
    }
    if (window_) {
      SDL_DestroyWindow(window_);
      window_ = nullptr;
    }
    if (vulkan_loader_loaded_) {
      SDL_Vulkan_UnloadLibrary();
      vulkan_loader_loaded_ = false;
    }
    if (video_initialized_) {
      SDL_QuitSubSystem(SDL_INIT_VIDEO);
      video_initialized_ = false;
    }
  }

  bool create_resources() {
    const PncVertex vertices[] = {
      {{-0.75F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
      {{0.75F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 1.0F, 0.0F, 1.0F}},
      {{0.0F, 0.75F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}},
    };
    const uint16_t indices[] = {0, 1, 2};
    QuadGlobalUniform global_uniform{};
    for (uint32_t index = 0; index < 4; ++index) {
      global_uniform.view_proj[index * 5] = 1.0F;
      global_uniform.light_vp[index * 5] = 1.0F;
    }

    vertex_buffer_ = device_->create_buffer({sizeof(vertices), RUse::Vertex, false});
    if (!vertex_buffer_) {
      ADD_FAILURE() << "create_buffer(vertex) failed";
      return false;
    }
    index_buffer_ = device_->create_buffer({sizeof(indices), RUse::Index, false});
    if (!index_buffer_) {
      ADD_FAILURE() << "create_buffer(index) failed";
      return false;
    }
    global_uniform_buffer_ = device_->create_buffer({sizeof(global_uniform), RUse::Uniform, false});
    if (!global_uniform_buffer_) {
      ADD_FAILURE() << "create_buffer(global uniform) failed";
      return false;
    }

    if (!expect_rerr("upload_buffer(vertex)", device_->upload_buffer(vertex_buffer_, 0, vertices, sizeof(vertices))) ||
      !expect_rerr("upload_buffer(index)", device_->upload_buffer(index_buffer_, 0, indices, sizeof(indices))) ||
      !expect_rerr("upload_buffer(global uniform)",
        device_->upload_buffer(global_uniform_buffer_, 0, &global_uniform, sizeof(global_uniform)))) {
      return false;
    }

    RHandle group_resources[] = {global_uniform_buffer_};
    global_group_ = device_->create_group(quad_shader::QUAD_GLOBAL_SET, group_resources, 1);
    if (!global_group_) {
      ADD_FAILURE() << "create_group(global) failed";
      return false;
    }

    const RShaderBlob shader_blob{QUAD_SPV, QUAD_SPV_SIZE, nullptr, 0, quad_shader::QUAD_VERTEX_ENTRY,
      quad_shader::QUAD_FRAGMENT_ENTRY};
    shader_ = device_->create_shader(shader_blob, quad_shader::QUAD_LAYOUT);
    if (!shader_) {
      ADD_FAILURE() << "create_shader(quad) failed";
      return false;
    }
    pipeline_ = device_->create_pipeline(make_quad_pipeline_desc(shader_));
    if (!pipeline_) {
      ADD_FAILURE() << "create_pipeline(quad) failed";
      return false;
    }
    return true;
  }

  void destroy_handle(RHandle& handle, const char* name) {
    if (!handle) {
      return;
    }
    const RHandle destroyed = handle;
    handle = 0;
    EXPECT_EQ(device_->destroy(destroyed), RErr::Ok) << name;
  }

  VulkanDevice* device() {
    return device_.get();
  }

  std::unique_ptr<VulkanDevice> device_;
  SDL_Window* window_{nullptr};
  RHandle vertex_buffer_{0};
  RHandle index_buffer_{0};
  RHandle global_uniform_buffer_{0};
  RHandle global_group_{0};
  RHandle shader_{0};
  RHandle pipeline_{0};
  bool video_initialized_{false};
  bool vulkan_loader_loaded_{false};
};

TEST_F(VulkanTriangleTest, renders_indexed_pnc_triangle) {
  VulkanDevice* vulkan_device = device();
  Cmd* command = vulkan_device->acquire_cmd();
  ASSERT_NE(command, nullptr);

  RHandle swapchain = 0;
  ASSERT_TRUE(vulkan_device->acquire_swapchain(&swapchain));

  RPassDesc pass{};
  pass.color = swapchain;
  pass.depth = 0;
  pass.load_c = RLoad::Clear;
  pass.load_d = RLoad::DontCare;
  pass.store_c = RStore::Store;
  pass.store_d = RStore::Discard;
  pass.clear_c[0] = CLEAR_COLOR[0];
  pass.clear_c[1] = CLEAR_COLOR[1];
  pass.clear_c[2] = CLEAR_COLOR[2];
  pass.clear_c[3] = CLEAR_COLOR[3];
  pass.clear_d = 1.0F;

  command->begin_render_pass(pass);
  command->bind_pipeline(pipeline_);
  command->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group_);
  command->bind_vertex(vertex_buffer_);
  command->bind_index(index_buffer_);
  command->draw_indexed(0, 3, 1);
  command->end_pass();
  ASSERT_TRUE(expect_rerr("VulkanDevice::submit", vulkan_device->submit(command)));

  VulkanSwapchainReadback readback;
  bool supported = true;
  const RErr readback_result = VulkanDeviceTestAccess::readback_swapchain(*vulkan_device, readback, supported);
  if (!supported) {
    GTEST_SKIP() << "Swapchain surface does not support transfer-source pixel readback";
  }
  ASSERT_TRUE(expect_rerr("VulkanDevice::readback_swapchain", readback_result));
  ASSERT_TRUE(expect_rerr("VulkanDevice::present", vulkan_device->present()));

  ASSERT_GT(readback.width, 0U);
  ASSERT_GT(readback.height, 0U);
  ASSERT_TRUE(readback.format == VulkanReadbackFormat::Bgra8Srgb || readback.format == VulkanReadbackFormat::Rgba8Srgb);
  ASSERT_GE(readback.row_pitch, static_cast<uint32_t>(readback.width) * sizeof(uint32_t));
  ASSERT_EQ(readback.pixels.size(), static_cast<size_t>(readback.row_pitch) * readback.height);

  const std::array<SamplePoint, 4> outside_points{{
    {1, 1},
    {readback.width - 2, 1},
    {1, readback.height - 2},
    {readback.width - 2, readback.height - 2},
  }};
  const std::array<float, 4> expected_clear = encode_srgb(CLEAR_COLOR);
  for (size_t index = 0; index < outside_points.size(); ++index) {
    SCOPED_TRACE(::testing::Message() << "outside point " << index);
    const std::array<float, 4> actual = read_pixel(readback, outside_points[index]);
    for (size_t channel = 0; channel < actual.size(); ++channel) {
      EXPECT_NEAR(actual[channel], expected_clear[channel], CLEAR_TOLERANCE) << "channel " << channel;
    }
  }

  const std::array<SamplePoint, 4> inside_points{{
    {readback.width / 5, readback.height / 3},
    {readback.width * 4 / 5, readback.height / 3},
    {readback.width / 2, readback.height * 4 / 5},
    {readback.width / 2, readback.height * 11 / 24},
  }};
  std::array<std::array<float, 4>, inside_points.size()> inside_pixels{};
  const float expected_clear_sum = expected_clear[0] + expected_clear[1] + expected_clear[2];
  for (size_t index = 0; index < inside_points.size(); ++index) {
    SCOPED_TRACE(::testing::Message() << "inside point " << index);
    const std::array<float, 3> weights = barycentric_weights(pixel_to_ndc(readback, inside_points[index]));
    ASSERT_GE(weights[0], 0.0F);
    ASSERT_GE(weights[1], 0.0F);
    ASSERT_GE(weights[2], 0.0F);

    inside_pixels[index] = read_pixel(readback, inside_points[index]);
    const std::array<float, 4> expected = expected_triangle_color(readback, inside_points[index]);
    for (size_t channel = 0; channel < expected.size(); ++channel) {
      EXPECT_NEAR(inside_pixels[index][channel], expected[channel], COLOR_TOLERANCE) << "channel " << channel;
    }
    EXPECT_GT(inside_pixels[index][0] + inside_pixels[index][1] + inside_pixels[index][2], expected_clear_sum + 0.1F);
  }

  EXPECT_GT(inside_pixels[0][0], inside_pixels[0][1]);
  EXPECT_GT(inside_pixels[1][1], inside_pixels[1][0]);
  EXPECT_GT(inside_pixels[2][2], inside_pixels[2][0]);
  EXPECT_NEAR(inside_pixels[3][0], inside_pixels[3][1], COLOR_TOLERANCE);
  EXPECT_NEAR(inside_pixels[3][1], inside_pixels[3][2], COLOR_TOLERANCE);
}

} // namespace
