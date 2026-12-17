#include <gtest/gtest.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "pixel_baseline.h"
#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "platform/triangle_scene.h"
#include "quad_spv.h"
#include "rhi/rhi.h"
#include "rhi/vulkan/vk_device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace {

constexpr uint32_t WINDOW_WIDTH = 320;
constexpr uint32_t WINDOW_HEIGHT = 240;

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
    EXPECT_EQ(device_->state(), RDeviceState::Idle);
    ASSERT_TRUE(expect_rerr("VulkanDevice::init", device_->init(window_)));
    EXPECT_EQ(device_->state(), RDeviceState::Ready);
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
    const std::array<PncVertex, 3> vertices = triangle_scene::VERTICES;
    const std::array<uint16_t, 3> indices = triangle_scene::INDICES;
    const QuadGlobalUniform global_uniform = triangle_scene::make_global_uniform();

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

    if (!expect_rerr("upload_buffer(vertex)",
          device_->upload_buffer(vertex_buffer_, 0, vertices.data(), sizeof(vertices))) ||
      !expect_rerr("upload_buffer(index)", device_->upload_buffer(index_buffer_, 0, indices.data(), sizeof(indices))) ||
      !expect_rerr("upload_buffer(global uniform)",
        device_->upload_buffer(global_uniform_buffer_, 0, &global_uniform, sizeof(global_uniform)))) {
      return false;
    }

    RGroupResource group_resources[] = {global_uniform_buffer_};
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

  template <typename Tag> void destroy_handle(RHandle<Tag>& handle, const char* name) {
    if (!handle) {
      return;
    }
    const RHandle<Tag> destroyed = handle;
    handle = {};
    EXPECT_EQ(device_->destroy(destroyed), RErr::Ok) << name;
  }

  VulkanDevice* device() {
    return device_.get();
  }

  std::unique_ptr<VulkanDevice> device_;
  SDL_Window* window_{nullptr};
  RBufferHandle vertex_buffer_{};
  RBufferHandle index_buffer_{};
  RBufferHandle global_uniform_buffer_{};
  RGroupHandle global_group_{};
  RShaderHandle shader_{};
  RPipelineHandle pipeline_{};
  bool video_initialized_{false};
  bool vulkan_loader_loaded_{false};
};

TEST(VulkanDeviceLifecycleTest, state_transitions_and_invalid_cancel) {
  VulkanDevice device;
  EXPECT_EQ(device.state(), RDeviceState::Idle);
  EXPECT_EQ(device.cancel(nullptr), RErr::BadState);
  EXPECT_NE(device.init(nullptr), RErr::Ok);
  EXPECT_EQ(device.state(), RDeviceState::Failed);
  device.shutdown();
  EXPECT_EQ(device.state(), RDeviceState::Idle);
}

TEST_F(VulkanTriangleTest, cancel_after_acquire_cmd_allows_subsequent_submit) {
  VulkanDevice* vulkan_device = device();
  EXPECT_EQ(vulkan_device->state(), RDeviceState::Ready);

  Cmd* canceled = vulkan_device->acquire_cmd();
  ASSERT_NE(canceled, nullptr);
  EXPECT_EQ(vulkan_device->acquire_cmd(), nullptr);
  EXPECT_EQ(vulkan_device->cancel(canceled), RErr::Ok);
  EXPECT_EQ(vulkan_device->cancel(canceled), RErr::BadState);

  Cmd* command = vulkan_device->acquire_cmd();
  ASSERT_NE(command, nullptr);
  RTextureHandle swapchain{};
  ASSERT_TRUE(vulkan_device->acquire_swapchain(&swapchain));

  RPassDesc pass{};
  pass.color = swapchain;
  pass.depth = {};
  pass.load_c = RLoad::Clear;
  pass.load_d = RLoad::DontCare;
  pass.store_c = RStore::Store;
  pass.store_d = RStore::Discard;
  pass.clear_c[0] = triangle_scene::CLEAR_COLOR[0];
  pass.clear_c[1] = triangle_scene::CLEAR_COLOR[1];
  pass.clear_c[2] = triangle_scene::CLEAR_COLOR[2];
  pass.clear_c[3] = triangle_scene::CLEAR_COLOR[3];
  pass.clear_d = 1.0F;

  command->begin_render_pass(pass);
  command->bind_pipeline(pipeline_);
  command->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group_);
  command->bind_vertex(vertex_buffer_);
  command->bind_index(index_buffer_);
  command->draw_indexed(0, 3, 1);
  command->end_pass();
  ASSERT_TRUE(expect_rerr("VulkanDevice::submit", vulkan_device->submit(command)));
  EXPECT_EQ(vulkan_device->cancel(command), RErr::BadState);
  ASSERT_TRUE(expect_rerr("VulkanDevice::present", vulkan_device->present()));
}

TEST_F(VulkanTriangleTest, renders_indexed_pnc_triangle) {
  VulkanDevice* vulkan_device = device();
  Cmd* command = vulkan_device->acquire_cmd();
  ASSERT_NE(command, nullptr);

  RTextureHandle swapchain{};
  ASSERT_TRUE(vulkan_device->acquire_swapchain(&swapchain));

  RPassDesc pass{};
  pass.color = swapchain;
  pass.depth = {};
  pass.load_c = RLoad::Clear;
  pass.load_d = RLoad::DontCare;
  pass.store_c = RStore::Store;
  pass.store_d = RStore::Discard;
  pass.clear_c[0] = triangle_scene::CLEAR_COLOR[0];
  pass.clear_c[1] = triangle_scene::CLEAR_COLOR[1];
  pass.clear_c[2] = triangle_scene::CLEAR_COLOR[2];
  pass.clear_c[3] = triangle_scene::CLEAR_COLOR[3];
  pass.clear_d = 1.0F;

  command->begin_render_pass(pass);
  command->bind_pipeline(pipeline_);
  command->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group_);
  command->bind_vertex(vertex_buffer_);
  command->bind_index(index_buffer_);
  command->draw_indexed(0, 3, 1);
  command->end_pass();
  ASSERT_TRUE(expect_rerr("VulkanDevice::submit", vulkan_device->submit(command)));

  if (!vulkan_device->supports_swapchain_readback()) {
    GTEST_SKIP() << "Swapchain surface does not support transfer-source pixel readback";
  }
  VulkanSwapchainReadback readback;
  ASSERT_TRUE(expect_rerr("VulkanDevice::readback_swapchain", vulkan_device->readback_swapchain(readback)));
  ASSERT_TRUE(expect_rerr("VulkanDevice::present", vulkan_device->present()));

  ASSERT_GT(readback.width, 0U);
  ASSERT_GT(readback.height, 0U);
  ASSERT_TRUE(readback.format == VulkanReadbackFormat::Bgra8Srgb || readback.format == VulkanReadbackFormat::Rgba8Srgb);
  ASSERT_GE(readback.row_pitch, static_cast<uint32_t>(readback.width) * sizeof(uint32_t));
  ASSERT_EQ(readback.pixels.size(), static_cast<size_t>(readback.row_pitch) * readback.height);

  const pixel_baseline::Frame frame = pixel_baseline::normalize_frame(readback.pixels.data(), readback.width,
    readback.height, readback.row_pitch, readback.format == VulkanReadbackFormat::Bgra8Srgb);
  const pixel_baseline::CheckResult result =
    pixel_baseline::check_frame("vulkan_triangle", frame, pixel_baseline::mode_from_environment());
  EXPECT_TRUE(result.ok) << result.message;
}

} // namespace
