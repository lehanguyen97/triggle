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

struct SampleSize {
  uint32_t width{0};
  uint32_t height{0};
};

enum class FrameResult {
  Ok,
  ReadbackUnsupported,
  Failed,
};

bool expect_rerr(const char* operation, RErr result) {
  EXPECT_EQ(result, RErr::Ok) << operation;
  return result == RErr::Ok;
}

class VulkanResizeTest : public ::testing::Test {
protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    video_initialized_ = true;

    ASSERT_TRUE(SDL_Vulkan_LoadLibrary(nullptr)) << SDL_GetError();
    vulkan_loader_loaded_ = true;

    window_ = SDL_CreateWindow("rhi_vulkan_resize_tests", static_cast<int>(WINDOW_WIDTH),
      static_cast<int>(WINDOW_HEIGHT), SDL_WINDOW_VULKAN);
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

  FrameResult render_and_readback(VulkanSwapchainReadback& readback) {
    Cmd* command = device_->acquire_cmd();
    if (command == nullptr) {
      ADD_FAILURE() << "acquire_cmd failed";
      return FrameResult::Failed;
    }

    RTextureHandle swapchain{};
    if (!device_->acquire_swapchain(&swapchain)) {
      (void)device_->cancel(command);
      ADD_FAILURE() << "acquire_swapchain failed";
      return FrameResult::Failed;
    }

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
    if (!expect_rerr("VulkanDevice::submit", device_->submit(command))) {
      return FrameResult::Failed;
    }

    if (!device_->supports_swapchain_readback()) {
      return FrameResult::ReadbackUnsupported;
    }
    if (!expect_rerr("VulkanDevice::readback_swapchain", device_->readback_swapchain(readback))) {
      return FrameResult::Failed;
    }
    if (!expect_rerr("VulkanDevice::present", device_->present())) {
      return FrameResult::Failed;
    }
    return FrameResult::Ok;
  }

  void validate_frame(const VulkanSwapchainReadback& readback, uint32_t expected_width, uint32_t expected_height) {
    ASSERT_EQ(readback.width, expected_width);
    ASSERT_EQ(readback.height, expected_height);
    ASSERT_TRUE(
      readback.format == VulkanReadbackFormat::Bgra8Srgb || readback.format == VulkanReadbackFormat::Rgba8Srgb);
    ASSERT_GE(readback.row_pitch, static_cast<uint32_t>(readback.width) * sizeof(uint32_t));
    ASSERT_EQ(readback.pixels.size(), static_cast<size_t>(readback.row_pitch) * readback.height);

    const pixel_baseline::Frame frame = pixel_baseline::normalize_frame(readback.pixels.data(), readback.width,
      readback.height, readback.row_pitch, readback.format == VulkanReadbackFormat::Bgra8Srgb);
    const pixel_baseline::CheckResult result =
      pixel_baseline::check_frame("vulkan_resize", frame, pixel_baseline::mode_from_environment());
    EXPECT_TRUE(result.ok) << result.message;
  }

  bool resize_device(uint32_t width, uint32_t height) {
    return expect_rerr("VulkanDevice::resize", device_->resize(width, height));
  }

  bool render_and_validate(uint32_t expected_width, uint32_t expected_height) {
    VulkanSwapchainReadback readback;
    if (render_and_readback(readback) != FrameResult::Ok) {
      return false;
    }
    validate_frame(readback, expected_width, expected_height);
    return true;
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

TEST_F(VulkanResizeTest, renders_after_resize_sequence) {
  VulkanSwapchainReadback baseline;
  const FrameResult baseline_result = render_and_readback(baseline);
  if (baseline_result == FrameResult::ReadbackUnsupported) {
    GTEST_SKIP() << "Swapchain surface does not support transfer-source pixel readback";
  }
  ASSERT_TRUE(baseline_result == FrameResult::Ok);
  validate_frame(baseline, WINDOW_WIDTH, WINDOW_HEIGHT);

  const std::array<SampleSize, 4> resize_sizes{{
    {640, 480},
    {320, 240},
    {1024, 768},
    {333, 777},
  }};
  for (size_t index = 0; index < resize_sizes.size(); ++index) {
    SCOPED_TRACE(
      ::testing::Message() << "resize to " << resize_sizes[index].width << "x" << resize_sizes[index].height);
    ASSERT_TRUE(resize_device(resize_sizes[index].width, resize_sizes[index].height));
    ASSERT_TRUE(render_and_validate(resize_sizes[index].width, resize_sizes[index].height));
  }

  ASSERT_TRUE(resize_device(0, 0));
  Cmd* command = device_->acquire_cmd();
  ASSERT_NE(command, nullptr);
  RTextureHandle swapchain{1};
  EXPECT_FALSE(device_->acquire_swapchain(&swapchain));
  EXPECT_EQ(swapchain, RTextureHandle{});
  EXPECT_EQ(device_->cancel(command), RErr::Ok);
  EXPECT_EQ(device_->cancel(command), RErr::BadState);

  ASSERT_TRUE(resize_device(WINDOW_WIDTH, WINDOW_HEIGHT));
  ASSERT_TRUE(render_and_validate(WINDOW_WIDTH, WINDOW_HEIGHT));
}

} // namespace
