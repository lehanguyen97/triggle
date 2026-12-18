#include <gtest/gtest.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "pixel_baseline.h"
#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "platform/triangle_scene.h"
#include "quad_spv.h"
#include "quad_wgsl.h"
#include "rhi/rhi.h"

#include <array>
#include <chrono>
#include <cmath>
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

// Barycentric interpolation of triangle_scene::VERTICES at normalized (160, 120)
// (Vulkan pixel center (160.5, 119.5), NDC ~(0.0031, -0.0042)) gives linear RGB
// ~(0.300, 0.304, 0.397), which sRGB-encodes to ~(149, 150, 169, 255).
constexpr std::array<uint8_t, 4> EXPECTED_CENTER_RGBA8{149, 150, 169, 255};
constexpr int CLEAR_PIXEL_TOLERANCE = 2;
constexpr int CENTER_PIXEL_TOLERANCE = 4;

bool strict_baseline_enabled() {
  const char* strict = std::getenv("TRIGGLE_STRICT_BASELINE");
  if (strict != nullptr && strict[0] != '\0' && std::string_view{strict} != "0") {
    return true;
  }
  return pixel_baseline::mode_from_environment() == pixel_baseline::Mode::Update;
}

void record_triangle_pass(rhi::CommandBuffer& cmd, rhi::Texture target, rhi::GraphicsPipeline pipeline,
  rhi::BindGroup global_group, rhi::Buffer vertex_buffer, rhi::Buffer index_buffer) {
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
  ASSERT_NE(pass, nullptr);
  pass->bind_pipeline(pipeline);
  pass->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group);
  pass->bind_vertex_buffer(0, vertex_buffer);
  pass->bind_index_buffer(index_buffer, rhi::IndexType::Uint16);
  pass->draw_indexed(3, 1, 0, 0, 0);
  pass->end();
}

std::unique_ptr<rhi::Device> create_test_device(bool enable_validation = true) {
  std::unique_ptr<rhi::Device> out;
  std::string err_msg;
  rhi::Error err = rhi::Error::Ok;
  rhi::DeviceDesc desc{};
  desc.enable_validation = enable_validation;
  rhi::Bootstrap* bootstrap = rhi::create_device_async(
    desc,
    [&out](std::unique_ptr<rhi::Device> dev) { out = std::move(dev); },
    [&err, &err_msg](rhi::Error e, std::string_view msg) {
      err = e;
      err_msg.assign(msg.data(), msg.size());
    });
  if (bootstrap) {
    rhi::destroy_bootstrap(bootstrap);
  }
  if (!out) {
    ADD_FAILURE() << "create_device_async failed (" << static_cast<int>(err) << "): " << err_msg;
  }
  return out;
}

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

class HeadlessVulkanTest : public ::testing::Test {
protected:
  void SetUp() override {
    device_ = create_test_device();
    ASSERT_NE(device_, nullptr);
    EXPECT_EQ(device_->backend(), rhi::Backend::Vulkan);
  }

  void TearDown() override {
    device_.reset();
  }

  std::unique_ptr<rhi::Device> device_;
};

TEST_F(HeadlessVulkanTest, creates_device_without_surface_and_copies_buffer) {
  constexpr std::array<uint32_t, 8> payload = {10u, 20u, 30u, 40u, 55u, 66u, 77u, 88u};
  const uint64_t byte_size = sizeof(payload);

  const rhi::Buffer src = device_->create_buffer({byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc});
  const rhi::Buffer dst = device_->create_buffer({byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc});
  ASSERT_TRUE(static_cast<bool>(src));
  ASSERT_TRUE(static_cast<bool>(dst));

  rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);
  rhi::CopyPass* copy = cmd->begin_copy_pass();
  ASSERT_NE(copy, nullptr);
  copy->upload_buffer(src, 0, std::as_bytes(std::span(payload)));
  copy->copy_buffer(src, 0, dst, 0, byte_size);
  const rhi::Readback rb = copy->readback_buffer(dst, 0, byte_size);
  ASSERT_TRUE(static_cast<bool>(rb));
  copy->end();

  const rhi::Fence fence = device_->submit(cmd);
  ASSERT_TRUE(static_cast<bool>(fence));

  std::vector<uint8_t> bytes;
  ASSERT_TRUE(wait_for_readback(*device_, rb, bytes));
  EXPECT_TRUE(device_->is_signaled(fence));
  device_->release(fence);

  ASSERT_EQ(bytes.size(), byte_size);
  std::array<uint32_t, 8> roundtrip{};
  std::memcpy(roundtrip.data(), bytes.data(), byte_size);
  EXPECT_EQ(roundtrip, payload);

  device_->destroy(dst);
  device_->destroy(src);
}

TEST_F(HeadlessVulkanTest, poll_readback_reports_bad_handle_for_null_unsubmitted_and_retired) {
  bool invoked = false;
  auto on_data = [&invoked](std::span<const std::byte>) { invoked = true; };

  EXPECT_EQ(device_->poll_readback(rhi::Readback{}, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_FALSE(invoked);

  constexpr std::array<uint32_t, 4> payload = {1u, 2u, 3u, 4u};
  const uint64_t byte_size = sizeof(payload);
  const rhi::Buffer buf = device_->create_buffer({byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc});
  ASSERT_TRUE(static_cast<bool>(buf));

  rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);
  rhi::CopyPass* copy = cmd->begin_copy_pass();
  ASSERT_NE(copy, nullptr);
  copy->upload_buffer(buf, 0, std::as_bytes(std::span(payload)));
  const rhi::Readback rb_ready = copy->readback_buffer(buf, 0, byte_size);
  ASSERT_TRUE(static_cast<bool>(rb_ready));
  copy->end();

  EXPECT_EQ(device_->poll_readback(rb_ready, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_FALSE(invoked);

  const rhi::Fence fence = device_->submit(cmd);
  ASSERT_TRUE(static_cast<bool>(fence));
  std::vector<uint8_t> bytes;
  ASSERT_TRUE(wait_for_readback(*device_, rb_ready, bytes));
  ASSERT_EQ(bytes.size(), byte_size);
  EXPECT_EQ(device_->poll_readback(rb_ready, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_FALSE(invoked);
  device_->release(fence);

  rhi::CommandBuffer* cancel_cmd = device_->acquire_command_buffer();
  ASSERT_NE(cancel_cmd, nullptr);
  rhi::CopyPass* cancel_copy = cancel_cmd->begin_copy_pass();
  ASSERT_NE(cancel_copy, nullptr);
  const rhi::Readback rb_cancel = cancel_copy->readback_buffer(buf, 0, byte_size);
  ASSERT_TRUE(static_cast<bool>(rb_cancel));
  cancel_copy->end();

  EXPECT_EQ(device_->poll_readback(rb_cancel, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_EQ(device_->cancel(cancel_cmd), rhi::Error::Ok);
  EXPECT_EQ(device_->poll_readback(rb_cancel, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_FALSE(invoked);

  rhi::CommandBuffer* destroy_cmd = device_->acquire_command_buffer();
  ASSERT_NE(destroy_cmd, nullptr);
  rhi::CopyPass* destroy_copy = destroy_cmd->begin_copy_pass();
  ASSERT_NE(destroy_copy, nullptr);
  const rhi::Readback rb_destroy = destroy_copy->readback_buffer(buf, 0, byte_size);
  ASSERT_TRUE(static_cast<bool>(rb_destroy));
  destroy_copy->end();

  const rhi::Fence destroy_fence = device_->submit(destroy_cmd);
  ASSERT_TRUE(static_cast<bool>(destroy_fence));
  device_->destroy(rb_destroy);
  EXPECT_EQ(device_->poll_readback(rb_destroy, on_data), rhi::ReadbackStatus::BadHandle);
  EXPECT_FALSE(invoked);
  device_->release(destroy_fence);

  device_->destroy(buf);
}

TEST_F(HeadlessVulkanTest, validates_spirv_magic_on_create_shader) {
  EXPECT_FALSE(static_cast<bool>(device_->create_shader({})));
  EXPECT_FALSE(
    static_cast<bool>(device_->create_shader({std::as_bytes(std::span<const uint8_t>(QUAD_WGSL, QUAD_WGSL_SIZE))})));

  const std::array<uint32_t, 5> bad_magic = {0x12345678u, 0x00010500u, 0u, 1u, 0u};
  EXPECT_FALSE(static_cast<bool>(device_->create_shader({std::as_bytes(std::span(bad_magic))})));

  const rhi::Shader valid =
    device_->create_shader({std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE))});
  EXPECT_TRUE(static_cast<bool>(valid));
  device_->destroy(valid);
}

TEST_F(HeadlessVulkanTest, enforces_bind_group_and_push_uniform_limits) {
  const rhi::Shader shader =
    device_->create_shader({std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE))});
  ASSERT_TRUE(static_cast<bool>(shader));

  const rhi::BindGroupLayout g0 = device_->create_bind_group_layout({quad_shader::QUAD_GLOBAL_BINDINGS});
  const rhi::BindGroupLayout empty_layout = device_->create_bind_group_layout({});
  ASSERT_TRUE(static_cast<bool>(g0));
  ASSERT_TRUE(static_cast<bool>(empty_layout));

  const std::array<rhi::ColorTargetDesc, 1> color_targets = {{{rhi::Format::BGRA8_SRGB, {}}}};
  const std::array<rhi::BindGroupLayout, 4> four_layouts = {g0, empty_layout, empty_layout, empty_layout};
  const std::array<rhi::BindGroupLayout, 3> three_layouts = {g0, empty_layout, empty_layout};

  auto make_desc = [&](std::span<const rhi::BindGroupLayout> layouts, uint32_t push_size) {
    rhi::GraphicsPipelineDesc desc{};
    desc.vertex_shader = shader;
    desc.fragment_shader = shader;
    desc.vertex_entry = quad_shader::QUAD_VERTEX_ENTRY;
    desc.fragment_entry = quad_shader::QUAD_FRAGMENT_ENTRY;
    desc.vertex_layouts = QUAD_VERTEX_LAYOUTS;
    desc.bind_group_layouts = layouts;
    desc.push_uniform_size = push_size;
    desc.push_uniform_stages =
      push_size > 0 ? (rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment) : rhi::ShaderStage::None;
    desc.color_targets = color_targets;
    desc.raster.cull = rhi::CullMode::None;
    return desc;
  };

  // 4 user groups with no push uniforms is valid.
  const rhi::GraphicsPipeline four_groups_no_push = device_->create_graphics_pipeline(make_desc(four_layouts, 0));
  EXPECT_TRUE(static_cast<bool>(four_groups_no_push));

  // 4 user groups WITH push uniforms violates the group-3 reservation rule.
  EXPECT_FALSE(static_cast<bool>(device_->create_graphics_pipeline(make_desc(four_layouts, 16))));

  // 3 user groups with max push uniform size (128 bytes) is valid.
  const rhi::GraphicsPipeline three_groups_max_push =
    device_->create_graphics_pipeline(make_desc(three_layouts, rhi::MAX_PUSH_UNIFORM_SIZE));
  EXPECT_TRUE(static_cast<bool>(three_groups_max_push));

  // Push uniform size exceeding 128 bytes is rejected.
  EXPECT_FALSE(
    static_cast<bool>(device_->create_graphics_pipeline(make_desc(three_layouts, rhi::MAX_PUSH_UNIFORM_SIZE + 4))));

  if (three_groups_max_push) {
    device_->destroy(three_groups_max_push);
  }
  if (four_groups_no_push) {
    device_->destroy(four_groups_no_push);
  }
  device_->destroy(empty_layout);
  device_->destroy(g0);
  device_->destroy(shader);
}

TEST_F(HeadlessVulkanTest, renders_indexed_pnc_triangle) {
  const std::array<PncVertex, 3> vertices = triangle_scene::VERTICES;
  const std::array<uint16_t, 3> indices = triangle_scene::INDICES;
  const QuadGlobalUniform global_uniform = triangle_scene::make_global_uniform();

  const rhi::Buffer vertex_buffer =
    device_->create_buffer({sizeof(vertices), rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
  const rhi::Buffer index_buffer =
    device_->create_buffer({sizeof(indices), rhi::BufferUsage::Index | rhi::BufferUsage::CopyDst});
  const rhi::Buffer global_uniform_buffer =
    device_->create_buffer({sizeof(global_uniform), rhi::BufferUsage::Uniform | rhi::BufferUsage::CopyDst});
  ASSERT_TRUE(static_cast<bool>(vertex_buffer));
  ASSERT_TRUE(static_cast<bool>(index_buffer));
  ASSERT_TRUE(static_cast<bool>(global_uniform_buffer));

  const rhi::BindGroupLayout global_layout = device_->create_bind_group_layout({quad_shader::QUAD_GLOBAL_BINDINGS});
  ASSERT_TRUE(static_cast<bool>(global_layout));
  const std::array<rhi::BindGroupEntry, 1> entries = {{
    {quad_shader::QUAD_GLOBAL_BINDING, global_uniform_buffer, 0, sizeof(global_uniform), {}, {}},
  }};
  const rhi::BindGroup global_group = device_->create_bind_group({global_layout, entries});
  ASSERT_TRUE(static_cast<bool>(global_group));

  const rhi::Shader shader =
    device_->create_shader({std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE))});
  ASSERT_TRUE(static_cast<bool>(shader));

  const QuadPipelineDesc pipeline_cfg = make_quad_pipeline_desc(shader, global_layout, rhi::Format::RGBA8_SRGB);
  const rhi::GraphicsPipeline pipeline = device_->create_graphics_pipeline(pipeline_cfg.desc());
  ASSERT_TRUE(static_cast<bool>(pipeline));

  rhi::TextureDesc tex_desc{};
  tex_desc.format = rhi::Format::RGBA8_SRGB;
  tex_desc.width = WINDOW_WIDTH;
  tex_desc.height = WINDOW_HEIGHT;
  tex_desc.usage = rhi::TextureUsage::ColorTarget | rhi::TextureUsage::CopySrc;
  const rhi::Texture offscreen = device_->create_texture(tex_desc);
  ASSERT_TRUE(static_cast<bool>(offscreen));

  const uint32_t row_pitch = (WINDOW_WIDTH * 4u + 255u) & ~255u;
  const uint64_t byte_size = static_cast<uint64_t>(row_pitch) * WINDOW_HEIGHT;
  const rhi::Buffer staging =
    device_->create_buffer({byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc});
  ASSERT_TRUE(static_cast<bool>(staging));

  rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);

  rhi::CopyPass* upload = cmd->begin_copy_pass();
  ASSERT_NE(upload, nullptr);
  upload->upload_buffer(vertex_buffer, 0, std::as_bytes(std::span(vertices)));
  upload->upload_buffer(index_buffer, 0, std::as_bytes(std::span(indices)));
  upload->upload_buffer(global_uniform_buffer, 0, std::as_bytes(std::span(&global_uniform, 1)));
  upload->end();

  record_triangle_pass(*cmd, offscreen, pipeline, global_group, vertex_buffer, index_buffer);

  rhi::CopyPass* readback_copy = cmd->begin_copy_pass();
  ASSERT_NE(readback_copy, nullptr);
  rhi::TextureRegion region{};
  region.width = WINDOW_WIDTH;
  region.height = WINDOW_HEIGHT;
  region.depth = 1;
  readback_copy->copy_texture_to_buffer(offscreen, region, staging, 0, row_pitch);
  const rhi::Readback rb = readback_copy->readback_buffer(staging, 0, byte_size);
  ASSERT_TRUE(static_cast<bool>(rb));
  readback_copy->end();

  const rhi::Fence fence = device_->submit(cmd);
  ASSERT_TRUE(static_cast<bool>(fence));

  std::vector<uint8_t> pixels;
  ASSERT_TRUE(wait_for_readback(*device_, rb, pixels));
  device_->release(fence);

  device_->destroy(staging);
  device_->destroy(offscreen);
  device_->destroy(pipeline);
  device_->destroy(shader);
  device_->destroy(global_group);
  device_->destroy(global_layout);
  device_->destroy(global_uniform_buffer);
  device_->destroy(index_buffer);
  device_->destroy(vertex_buffer);

  ASSERT_EQ(pixels.size(), byte_size);

  const pixel_baseline::Frame frame =
    pixel_baseline::normalize_frame(pixels.data(), WINDOW_WIDTH, WINDOW_HEIGHT, row_pitch, /*is_bgra=*/false);
  EXPECT_FALSE(pixel_baseline::is_blank(frame));

  for (size_t ch = 0; ch < 4; ++ch) {
    EXPECT_LE(std::abs(static_cast<int>(frame.rgba[ch]) - static_cast<int>(triangle_scene::CLEAR_COLOR_RGBA8[ch])),
      CLEAR_PIXEL_TOLERANCE)
      << "corner (0, 0) channel " << ch;
  }

  constexpr size_t center_offset = (static_cast<size_t>(WINDOW_HEIGHT / 2) * WINDOW_WIDTH + (WINDOW_WIDTH / 2)) * 4;
  int max_clear_delta = 0;
  for (size_t ch = 0; ch < 3; ++ch) {
    max_clear_delta = std::max(max_clear_delta,
      std::abs(static_cast<int>(frame.rgba[center_offset + ch]) -
        static_cast<int>(triangle_scene::CLEAR_COLOR_RGBA8[ch])));
  }
  EXPECT_GT(max_clear_delta, pixel_baseline::BLANK_CHANNEL_TOLERANCE);
  for (size_t ch = 0; ch < 4; ++ch) {
    EXPECT_LE(std::abs(static_cast<int>(frame.rgba[center_offset + ch]) - static_cast<int>(EXPECTED_CENTER_RGBA8[ch])),
      CENTER_PIXEL_TOLERANCE)
      << "center (160, 120) channel " << ch;
  }

  if (strict_baseline_enabled()) {
    const pixel_baseline::CheckResult result =
      pixel_baseline::check_frame("vulkan_triangle", frame, pixel_baseline::mode_from_environment());
    EXPECT_TRUE(result.ok) << result.message;
  }
}

class VulkanTriangleTest : public ::testing::Test {
protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
    video_initialized_ = true;

    ASSERT_TRUE(SDL_Vulkan_LoadLibrary(nullptr)) << SDL_GetError();
    vulkan_loader_loaded_ = true;

    // VulkanSwapchain treats SDL_WINDOW_HIDDEN as suspended, so acquire_swapchain returns empty on hidden windows.
    window_ = SDL_CreateWindow("rhi_vulkan_tests", static_cast<int>(WINDOW_WIDTH), static_cast<int>(WINDOW_HEIGHT),
      SDL_WINDOW_VULKAN);
    ASSERT_NE(window_, nullptr) << SDL_GetError();

    device_ = create_test_device();
    ASSERT_NE(device_, nullptr);
    surface_ = device_->create_surface(window_);
    ASSERT_TRUE(static_cast<bool>(surface_));
    ASSERT_TRUE(create_resources());
  }

  void TearDown() override {
    if (device_) {
      if (global_group_) {
        device_->destroy(global_group_);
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
    return true;
  }

  void record_triangle(rhi::CommandBuffer& cmd, rhi::Texture target, rhi::GraphicsPipeline pipeline) const {
    record_triangle_pass(cmd, target, pipeline, global_group_, vertex_buffer_, index_buffer_);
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
  bool video_initialized_{false};
  bool vulkan_loader_loaded_{false};
};

TEST_F(VulkanTriangleTest, cancel_after_acquire_cmd_allows_subsequent_submit) {
  rhi::CommandBuffer* canceled = device_->acquire_command_buffer();
  ASSERT_NE(canceled, nullptr);
  EXPECT_EQ(device_->acquire_command_buffer(), nullptr);
  EXPECT_EQ(device_->cancel(canceled), rhi::Error::Ok);
  EXPECT_EQ(device_->cancel(canceled), rhi::Error::BadState);

  rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);
  const rhi::SwapchainImage swap = cmd->acquire_swapchain(surface_);
  ASSERT_TRUE(static_cast<bool>(swap));

  record_triangle(*cmd, swap.texture, pipeline_);
  const rhi::Fence fence = device_->submit(cmd);
  ASSERT_TRUE(static_cast<bool>(fence));
  EXPECT_EQ(device_->cancel(cmd), rhi::Error::BadState);
  device_->release(fence);
}

TEST_F(VulkanTriangleTest, acquires_renders_and_presents_swapchain) {
  constexpr int FRAME_COUNT = 3;
  for (int frame = 0; frame < FRAME_COUNT; ++frame) {
    SCOPED_TRACE(::testing::Message() << "frame " << frame);
    device_->tick();
    rhi::CommandBuffer* cmd = device_->acquire_command_buffer();
    ASSERT_NE(cmd, nullptr);
    const rhi::SwapchainImage swap = cmd->acquire_swapchain(surface_);
    ASSERT_TRUE(static_cast<bool>(swap));
    EXPECT_GT(swap.width, 0u);
    EXPECT_GT(swap.height, 0u);
    EXPECT_TRUE(swap.format == rhi::Format::BGRA8_SRGB || swap.format == rhi::Format::RGBA8_SRGB);

    record_triangle(*cmd, swap.texture, pipeline_);
    const rhi::Fence fence = device_->submit(cmd);
    ASSERT_TRUE(static_cast<bool>(fence));
    device_->release(fence);
  }
}

} // namespace
