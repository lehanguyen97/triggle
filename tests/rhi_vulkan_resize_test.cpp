#include <gtest/gtest.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "pixel_baseline.h"
#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "platform/triangle_scene.h"
#include "quad_spv.h"
#include "rhi/rhi.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

constexpr uint32_t WINDOW_WIDTH = 320;
constexpr uint32_t WINDOW_HEIGHT = 240;

bool strict_baseline_enabled() {
  const char* strict = std::getenv("TRIGGLE_STRICT_BASELINE");
  if (strict != nullptr && strict[0] != '\0' && std::string_view{strict} != "0") {
    return true;
  }
  return pixel_baseline::mode_from_environment() == pixel_baseline::Mode::Update;
}

struct SampleSize {
  uint32_t width{0};
  uint32_t height{0};
};

struct CapturedFrame {
  std::vector<uint8_t> pixels;
  uint32_t width{0};
  uint32_t height{0};
  uint32_t row_pitch{0};
  rhi::Format format{rhi::Format::Undefined};
};

bool wait_for_readback(rhi::Device& device, rhi::Readback readback, std::vector<uint8_t>& out_bytes) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (std::chrono::steady_clock::now() < deadline) {
    device.tick();
    const rhi::ReadbackStatus status =
      device.poll_readback(readback, [&out_bytes](std::span<const std::byte> data) {
        out_bytes.resize(data.size());
        if (!data.empty()) {
          std::memcpy(out_bytes.data(), data.data(), data.size());
        }
      });
    switch (status) {
    case rhi::ReadbackStatus::Ready:
      return true;
    case rhi::ReadbackStatus::Pending:
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      break;
    case rhi::ReadbackStatus::Failed:
    case rhi::ReadbackStatus::BadHandle:
      return false;
    }
  }
  device.destroy(readback);
  return false;
}

class VulkanResizeTest : public ::testing::Test {
protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    video_initialized_ = true;

    ASSERT_TRUE(SDL_Vulkan_LoadLibrary(nullptr)) << SDL_GetError();
    vulkan_loader_loaded_ = true;

    // VulkanSwapchain treats SDL_WINDOW_HIDDEN as suspended, so acquire_swapchain returns empty on hidden windows.
    window_ = SDL_CreateWindow("rhi_vulkan_resize_tests", static_cast<int>(WINDOW_WIDTH),
      static_cast<int>(WINDOW_HEIGHT), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    ASSERT_NE(window_, nullptr) << SDL_GetError();

    rhi::DeviceDesc desc{};
    desc.enable_validation = true;
    std::string err_msg;
    rhi::Error err = rhi::Error::Ok;
    rhi::Bootstrap* bootstrap = rhi::create_device_async(
      desc,
      [this](std::unique_ptr<rhi::Device> dev) { device_ = std::move(dev); },
      [&err, &err_msg](rhi::Error e, std::string_view msg) {
        err = e;
        err_msg.assign(msg.data(), msg.size());
      });
    if (bootstrap) {
      rhi::destroy_bootstrap(bootstrap);
    }
    ASSERT_NE(device_, nullptr) << "create_device_async failed (" << static_cast<int>(err) << "): " << err_msg;

    surface_ = device_->create_surface(window_);
    ASSERT_TRUE(static_cast<bool>(surface_));
    ASSERT_TRUE(create_resources());
  }

  void TearDown() override {
    if (device_) {
      if (offscreen_texture_) {
        device_->destroy(offscreen_texture_);
      }
      if (staging_buffer_) {
        device_->destroy(staging_buffer_);
      }
      if (global_group_) {
        device_->destroy(global_group_);
      }
      if (offscreen_pipeline_) {
        device_->destroy(offscreen_pipeline_);
      }
      if (pipeline_) {
        device_->destroy(pipeline_);
      }
      if (shader_) {
        device_->destroy(shader_);
      }
      if (global_layout_) {
        device_->destroy(global_layout_);
      }
      if (index_buffer_) {
        device_->destroy(index_buffer_);
      }
      if (vertex_buffer_) {
        device_->destroy(vertex_buffer_);
      }
      if (global_uniform_buffer_) {
        device_->destroy(global_uniform_buffer_);
      }
      if (surface_) {
        device_->destroy(surface_);
      }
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

    vertex_buffer_ = device_->create_buffer({sizeof(vertices), rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
    index_buffer_ = device_->create_buffer({sizeof(indices), rhi::BufferUsage::Index | rhi::BufferUsage::CopyDst});
    global_uniform_buffer_ =
      device_->create_buffer({sizeof(global_uniform), rhi::BufferUsage::Uniform | rhi::BufferUsage::CopyDst});
    if (!vertex_buffer_ || !index_buffer_ || !global_uniform_buffer_) {
      ADD_FAILURE() << "buffer creation failed";
      return false;
    }

    rhi::CommandBuffer* upload_cmd = device_->acquire_command_buffer();
    if (!upload_cmd) {
      ADD_FAILURE() << "acquire_command_buffer(upload) failed";
      return false;
    }
    rhi::CopyPass* copy = upload_cmd->begin_copy_pass();
    if (!copy) {
      (void)device_->cancel(upload_cmd);
      ADD_FAILURE() << "begin_copy_pass(upload) failed";
      return false;
    }
    copy->upload_buffer(vertex_buffer_, 0, std::as_bytes(std::span(vertices)));
    copy->upload_buffer(index_buffer_, 0, std::as_bytes(std::span(indices)));
    copy->upload_buffer(global_uniform_buffer_, 0, std::as_bytes(std::span(&global_uniform, 1)));
    copy->end();
    const rhi::Fence upload_fence = device_->submit(upload_cmd);
    if (!upload_fence) {
      ADD_FAILURE() << "submit(upload) failed";
      return false;
    }
    device_->release(upload_fence);

    global_layout_ = device_->create_bind_group_layout({quad_shader::QUAD_GLOBAL_BINDINGS});
    if (!global_layout_) {
      ADD_FAILURE() << "create_bind_group_layout failed";
      return false;
    }
    const std::array<rhi::BindGroupEntry, 1> entries = {{
      {quad_shader::QUAD_GLOBAL_BINDING, global_uniform_buffer_, 0, sizeof(global_uniform), {}, {}},
    }};
    global_group_ = device_->create_bind_group({global_layout_, entries});
    if (!global_group_) {
      ADD_FAILURE() << "create_bind_group failed";
      return false;
    }

    shader_ = device_->create_shader({std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE))});
    if (!shader_) {
      ADD_FAILURE() << "create_shader failed";
      return false;
    }
    const QuadPipelineDesc cfg = make_quad_pipeline_desc(shader_, global_layout_, device_->surface_format(surface_));
    pipeline_ = device_->create_graphics_pipeline(cfg.desc());
    if (!pipeline_) {
      ADD_FAILURE() << "create_graphics_pipeline failed";
      return false;
    }
    const QuadPipelineDesc offscreen_cfg = make_quad_pipeline_desc(shader_, global_layout_, rhi::Format::RGBA8_SRGB);
    offscreen_pipeline_ = device_->create_graphics_pipeline(offscreen_cfg.desc());
    if (!offscreen_pipeline_) {
      ADD_FAILURE() << "create_graphics_pipeline(offscreen) failed";
      return false;
    }
    return true;
  }

  bool record_triangle(rhi::CommandBuffer& cmd, rhi::Texture target, rhi::GraphicsPipeline pipeline) const {
    rhi::ColorAttachment color{};
    color.texture = target;
    color.load_op = rhi::LoadOp::Clear;
    color.store_op = rhi::StoreOp::Store;
    color.clear_color[0] = triangle_scene::CLEAR_COLOR[0];
    color.clear_color[1] = triangle_scene::CLEAR_COLOR[1];
    color.clear_color[2] = triangle_scene::CLEAR_COLOR[2];
    color.clear_color[3] = triangle_scene::CLEAR_COLOR[3];

    rhi::RenderPassDesc pass_desc{};
    pass_desc.color_attachments = std::span(&color, 1);

    rhi::RenderPass* pass = cmd.begin_render_pass(pass_desc);
    if (!pass) {
      ADD_FAILURE() << "begin_render_pass failed";
      return false;
    }
    pass->bind_pipeline(pipeline);
    pass->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group_);
    pass->bind_vertex_buffer(0, vertex_buffer_);
    pass->bind_index_buffer(index_buffer_, rhi::IndexType::Uint16);
    pass->draw_indexed(3, 1, 0, 0, 0);
    pass->end();
    return true;
  }

  bool render_and_readback(CapturedFrame& captured) {
    rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
    if (!cmd) {
      ADD_FAILURE() << "acquire_command_buffer failed";
      return false;
    }
    const rhi::SwapchainImage swap = cmd->acquire_swapchain(surface_);
    if (!swap) {
      (void)device_->cancel(cmd);
      ADD_FAILURE() << "acquire_swapchain failed";
      return false;
    }

    if (!record_triangle(*cmd, swap.texture, pipeline_)) {
      (void)device_->cancel(cmd);
      return false;
    }

    if (!offscreen_texture_ || offscreen_width_ != swap.width || offscreen_height_ != swap.height) {
      if (offscreen_texture_) {
        device_->destroy(offscreen_texture_);
        offscreen_texture_ = {};
        offscreen_width_ = 0;
        offscreen_height_ = 0;
      }
      rhi::TextureDesc tex_desc{};
      tex_desc.format = rhi::Format::RGBA8_SRGB;
      tex_desc.width = swap.width;
      tex_desc.height = swap.height;
      tex_desc.usage = rhi::TextureUsage::ColorTarget | rhi::TextureUsage::CopySrc;
      offscreen_texture_ = device_->create_texture(tex_desc);
      if (!offscreen_texture_) {
        (void)device_->cancel(cmd);
        ADD_FAILURE() << "create_texture(offscreen) failed";
        return false;
      }
      offscreen_width_ = swap.width;
      offscreen_height_ = swap.height;
    }

    if (!record_triangle(*cmd, offscreen_texture_, offscreen_pipeline_)) {
      (void)device_->cancel(cmd);
      return false;
    }

    const uint32_t row_pitch = (swap.width * 4u + 255u) & ~255u;
    const uint64_t byte_size = static_cast<uint64_t>(row_pitch) * swap.height;
    if (!staging_buffer_ || staging_capacity_ < byte_size) {
      if (staging_buffer_) {
        device_->destroy(staging_buffer_);
        staging_buffer_ = {};
        staging_capacity_ = 0;
      }
      staging_buffer_ = device_->create_buffer({byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc});
      if (!staging_buffer_) {
        (void)device_->cancel(cmd);
        ADD_FAILURE() << "create_buffer(staging) failed";
        return false;
      }
      staging_capacity_ = byte_size;
    }

    rhi::CopyPass* copy = cmd->begin_copy_pass();
    if (!copy) {
      (void)device_->cancel(cmd);
      ADD_FAILURE() << "begin_copy_pass failed";
      return false;
    }
    rhi::TextureRegion region{};
    region.width = swap.width;
    region.height = swap.height;
    region.depth = 1;
    copy->copy_texture_to_buffer(offscreen_texture_, region, staging_buffer_, 0, row_pitch);
    const rhi::Readback rb = copy->readback_buffer(staging_buffer_, 0, byte_size);
    copy->end();
    if (!rb) {
      (void)device_->cancel(cmd);
      ADD_FAILURE() << "readback_buffer failed";
      return false;
    }

    const rhi::Fence fence = device_->submit(cmd);
    if (!fence) {
      ADD_FAILURE() << "submit failed";
      return false;
    }
    if (!wait_for_readback(*device_, rb, captured.pixels)) {
      device_->release(fence);
      ADD_FAILURE() << "wait_for_readback timed out";
      return false;
    }
    device_->release(fence);

    captured.width = swap.width;
    captured.height = swap.height;
    captured.row_pitch = row_pitch;
    captured.format = rhi::Format::RGBA8_SRGB;
    return true;
  }

  void validate_frame(const CapturedFrame& captured, uint32_t expected_width, uint32_t expected_height) {
    ASSERT_EQ(captured.width, expected_width);
    ASSERT_EQ(captured.height, expected_height);
    ASSERT_EQ(captured.format, rhi::Format::RGBA8_SRGB);
    ASSERT_GE(captured.row_pitch, captured.width * sizeof(uint32_t));
    ASSERT_EQ(captured.pixels.size(), static_cast<size_t>(captured.row_pitch) * captured.height);

    const pixel_baseline::Frame frame = pixel_baseline::normalize_frame(captured.pixels.data(), captured.width,
      captured.height, captured.row_pitch, /*is_bgra=*/false);
    if (pixel_baseline::is_blank(frame)) {
      const std::filesystem::path artifact = pixel_baseline::artifact_path("vulkan_resize", frame);
      std::string artifact_error;
      (void)pixel_baseline::write_ppm(artifact, frame, artifact_error);
      ADD_FAILURE() << "readback appears blank (artifact " << artifact.string() << ")"
                    << (artifact_error.empty() ? "" : "; " + artifact_error);
      return;
    }
    if (strict_baseline_enabled()) {
      const pixel_baseline::CheckResult result =
        pixel_baseline::check_frame("vulkan_resize", frame, pixel_baseline::mode_from_environment());
      EXPECT_TRUE(result.ok) << result.message;
    }
  }

  bool resize_surface(uint32_t width, uint32_t height) {
    if (width > 0 && height > 0) {
      if (!SDL_SetWindowSize(window_, static_cast<int>(width), static_cast<int>(height))) {
        ADD_FAILURE() << "SDL_SetWindowSize failed: " << SDL_GetError();
        return false;
      }
      SDL_SyncWindow(window_);
      SDL_PumpEvents();
    }
    const rhi::Error err = device_->resize_surface(surface_, width, height);
    EXPECT_EQ(err, rhi::Error::Ok);
    return err == rhi::Error::Ok;
  }

  bool render_and_validate(uint32_t expected_width, uint32_t expected_height) {
    CapturedFrame captured;
    if (!render_and_readback(captured)) {
      return false;
    }
    validate_frame(captured, expected_width, expected_height);
    return true;
  }

  std::unique_ptr<rhi::Device> device_;
  SDL_Window* window_{nullptr};
  rhi::Surface surface_{};
  rhi::Buffer vertex_buffer_{};
  rhi::Buffer index_buffer_{};
  rhi::Buffer global_uniform_buffer_{};
  rhi::BindGroupLayout global_layout_{};
  rhi::BindGroup global_group_{};
  rhi::Shader shader_{};
  rhi::GraphicsPipeline pipeline_{};
  rhi::GraphicsPipeline offscreen_pipeline_{};
  rhi::Texture offscreen_texture_{};
  uint32_t offscreen_width_{0};
  uint32_t offscreen_height_{0};
  rhi::Buffer staging_buffer_{};
  uint64_t staging_capacity_{0};
  bool video_initialized_{false};
  bool vulkan_loader_loaded_{false};
};

TEST_F(VulkanResizeTest, renders_after_resize_sequence) {
  ASSERT_TRUE(render_and_validate(WINDOW_WIDTH, WINDOW_HEIGHT));

  const std::array<SampleSize, 4> resize_sizes{{
    {640, 480},
    {320, 240},
    {1024, 768},
    {333, 777},
  }};
  for (size_t index = 0; index < resize_sizes.size(); ++index) {
    SCOPED_TRACE(
      ::testing::Message() << "resize to " << resize_sizes[index].width << "x" << resize_sizes[index].height);
    ASSERT_TRUE(resize_surface(resize_sizes[index].width, resize_sizes[index].height));
    ASSERT_TRUE(render_and_validate(resize_sizes[index].width, resize_sizes[index].height));
  }

  ASSERT_TRUE(resize_surface(0, 0));
  rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);
  const rhi::SwapchainImage suspended = cmd->acquire_swapchain(surface_);
  EXPECT_FALSE(static_cast<bool>(suspended));
  EXPECT_EQ(device_->cancel(cmd), rhi::Error::Ok);
  EXPECT_EQ(device_->cancel(cmd), rhi::Error::BadState);

  ASSERT_TRUE(resize_surface(WINDOW_WIDTH, WINDOW_HEIGHT));
  ASSERT_TRUE(render_and_validate(WINDOW_WIDTH, WINDOW_HEIGHT));
}

} // namespace
