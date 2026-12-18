#include <gtest/gtest.h>

#include "quad_spv.h"
#include "quad_wgsl.h"
#include "rhi/vulkan/vk_state.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace {
using rhi::vulkan::CmdBindingState;
using rhi::vulkan::HandleTracker;

void bind_draw_state(CmdBindingState& state, rhi::GraphicsPipeline pipeline, rhi::BindGroup g0, rhi::BindGroup g1,
  rhi::Buffer vertex, rhi::Buffer index) {
  EXPECT_EQ(state.bind_pipeline(pipeline), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(0, g0), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(1, g1), rhi::Error::Ok);
  EXPECT_EQ(state.bind_vertex_buffer(0, vertex), rhi::Error::Ok);
  EXPECT_EQ(state.bind_index_buffer(index, rhi::IndexType::Uint16), rhi::Error::Ok);
}
} // namespace

TEST(rhi_cmd_state_test, cmd_binding_state) {
  HandleTracker handles;
  const rhi::GraphicsPipeline pipeline = handles.allocate<rhi::GraphicsPipelineTag>();
  const rhi::GraphicsPipeline other_pipeline = handles.allocate<rhi::GraphicsPipelineTag>();
  const rhi::BindGroup g0 = handles.allocate<rhi::BindGroupTag>();
  const rhi::BindGroup g1 = handles.allocate<rhi::BindGroupTag>();
  const rhi::BindGroup g2 = handles.allocate<rhi::BindGroupTag>();
  const rhi::BindGroup g3 = handles.allocate<rhi::BindGroupTag>();
  const rhi::Buffer vertex = handles.allocate<rhi::BufferTag>();
  const rhi::Buffer instance = handles.allocate<rhi::BufferTag>();
  const rhi::Buffer index = handles.allocate<rhi::BufferTag>();

  CmdBindingState state(handles);
  EXPECT_EQ(state.error(), rhi::Error::Ok);
  EXPECT_EQ(state.pipeline(), rhi::GraphicsPipeline{});
  EXPECT_EQ(state.validate_draw(true), rhi::Error::BadState);
  EXPECT_EQ(state.error(), rhi::Error::BadState);
  EXPECT_EQ(state.bind_pipeline(pipeline), rhi::Error::BadState);

  state.reset();
  EXPECT_EQ(state.error(), rhi::Error::Ok);
  EXPECT_EQ(state.bind_pipeline(pipeline), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(0, g0), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(1, g1), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(2, g2), rhi::Error::Ok);
  EXPECT_EQ(state.bind_group(3, g3), rhi::Error::Ok);
  EXPECT_EQ(state.bind_vertex_buffer(0, vertex), rhi::Error::Ok);
  EXPECT_EQ(state.bind_vertex_buffer(1, instance), rhi::Error::Ok);
  EXPECT_EQ(state.validate_draw(false), rhi::Error::Ok);
  EXPECT_EQ(state.validate_draw(true), rhi::Error::BadState);

  state.reset();
  bind_draw_state(state, pipeline, g0, g1, vertex, index);
  EXPECT_EQ(state.validate_draw(true), rhi::Error::Ok);
  EXPECT_EQ(state.groups()[0], g0);
  EXPECT_EQ(state.groups()[1], g1);
  EXPECT_EQ(state.vertex_buffers()[0], vertex);
  EXPECT_EQ(state.index_buffer(), index);
  EXPECT_EQ(state.index_type(), rhi::IndexType::Uint16);

  EXPECT_EQ(state.bind_pipeline(other_pipeline), rhi::Error::Ok);
  EXPECT_EQ(state.pipeline(), other_pipeline);
  EXPECT_EQ(state.groups()[0], rhi::BindGroup{});
  EXPECT_EQ(state.groups()[1], rhi::BindGroup{});
  EXPECT_EQ(state.vertex_buffers()[0], vertex);
  EXPECT_EQ(state.index_buffer(), index);

  CmdBindingState invalid_group(handles);
  EXPECT_EQ(invalid_group.bind_group(rhi::MAX_BIND_GROUPS, g0), rhi::Error::BadState);
  EXPECT_EQ(invalid_group.error(), rhi::Error::BadState);
  EXPECT_EQ(invalid_group.bind_group(0, g0), rhi::Error::BadState);

  CmdBindingState invalid_vb(handles);
  EXPECT_EQ(invalid_vb.bind_vertex_buffer(rhi::vulkan::MAX_VERTEX_BUFFERS, vertex), rhi::Error::BadState);
  EXPECT_EQ(invalid_vb.error(), rhi::Error::BadState);

  CmdBindingState null_pipeline(handles);
  EXPECT_EQ(null_pipeline.bind_pipeline(rhi::GraphicsPipeline{}), rhi::Error::BadHandle);
  CmdBindingState null_group(handles);
  EXPECT_EQ(null_group.bind_group(0, rhi::BindGroup{}), rhi::Error::BadHandle);
  CmdBindingState null_vertex(handles);
  EXPECT_EQ(null_vertex.bind_vertex_buffer(0, rhi::Buffer{}), rhi::Error::BadHandle);
  CmdBindingState null_index(handles);
  EXPECT_EQ(null_index.bind_index_buffer(rhi::Buffer{}, rhi::IndexType::Uint32), rhi::Error::BadHandle);

  const rhi::Buffer stale = handles.allocate<rhi::BufferTag>();
  EXPECT_EQ(handles.retire(stale), rhi::Error::Ok);
  CmdBindingState stale_bind(handles);
  EXPECT_EQ(stale_bind.bind_vertex_buffer(0, stale), rhi::Error::BadHandle);
  EXPECT_EQ(stale_bind.bind_index_buffer(index, rhi::IndexType::Uint16), rhi::Error::BadHandle);

  const rhi::Buffer stale_vertex = handles.allocate<rhi::BufferTag>();
  CmdBindingState stale_draw(handles);
  bind_draw_state(stale_draw, pipeline, g0, g1, stale_vertex, index);
  EXPECT_EQ(stale_draw.validate_draw(true), rhi::Error::Ok);
  EXPECT_EQ(handles.retire(stale_vertex), rhi::Error::Ok);
  EXPECT_EQ(stale_draw.validate_draw(true), rhi::Error::BadHandle);

  const rhi::BindGroup stale_group = handles.allocate<rhi::BindGroupTag>();
  CmdBindingState stale_group_draw(handles);
  bind_draw_state(stale_group_draw, pipeline, g0, stale_group, vertex, index);
  EXPECT_EQ(handles.retire(stale_group), rhi::Error::Ok);
  EXPECT_EQ(stale_group_draw.validate_draw(true), rhi::Error::BadHandle);
}

TEST(rhi_cmd_state_test, pipeline_bind_group_and_push_uniform_limits) {
  using rhi::vulkan::validate_pipeline_bind_groups;

  EXPECT_EQ(validate_pipeline_bind_groups(0, 0), rhi::Error::Ok);
  EXPECT_EQ(validate_pipeline_bind_groups(4, 0), rhi::Error::Ok);
  EXPECT_EQ(validate_pipeline_bind_groups(5, 0), rhi::Error::Unsupported);

  EXPECT_EQ(validate_pipeline_bind_groups(0, 64), rhi::Error::Ok);
  EXPECT_EQ(validate_pipeline_bind_groups(3, rhi::MAX_PUSH_UNIFORM_SIZE), rhi::Error::Ok);
  EXPECT_EQ(validate_pipeline_bind_groups(4, 16), rhi::Error::Unsupported);
  EXPECT_EQ(validate_pipeline_bind_groups(0, rhi::MAX_PUSH_UNIFORM_SIZE + 4), rhi::Error::Unsupported);
}

TEST(rhi_cmd_state_test, spirv_header_validation) {
  using rhi::vulkan::validate_spirv_header;

  EXPECT_TRUE(validate_spirv_header(std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE))));
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span<const uint8_t>(QUAD_WGSL, QUAD_WGSL_SIZE))));
  EXPECT_FALSE(validate_spirv_header({}));

  const std::array<uint32_t, 4> truncated = {rhi::SPIRV_MAGIC, 0x00010500u, 0u, 1u};
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span(truncated))));

  const std::array<uint8_t, 21> unaligned = {0x03, 0x02, 0x23, 0x07};
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span(unaligned))));

  const std::array<uint32_t, 5> bad_magic = {0xdeadbeefu, 0x00010500u, 0u, 1u, 0u};
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span(bad_magic))));

  const std::array<uint32_t, 5> zero_bound = {rhi::SPIRV_MAGIC, 0x00010500u, 0u, 0u, 0u};
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span(zero_bound))));

  const std::array<uint32_t, 5> nonzero_schema = {rhi::SPIRV_MAGIC, 0x00010500u, 0u, 1u, 1u};
  EXPECT_FALSE(validate_spirv_header(std::as_bytes(std::span(nonzero_schema))));
}

namespace {

class DummyCommandBuffer final : public rhi::CommandBuffer {
public:
  enum class PassKind { None, Copy, Render, Compute };

  rhi::SwapchainImage acquire_swapchain(rhi::Surface) override {
    if (pass_ != PassKind::None) {
      return {};
    }
    return {rhi::Texture{1}, 320, 240, rhi::Format::BGRA8_SRGB};
  }
  rhi::CopyPass* begin_copy_pass() override {
    if (pass_ != PassKind::None) {
      return nullptr;
    }
    pass_ = PassKind::Copy;
    return &copy_;
  }
  rhi::RenderPass* begin_render_pass(const rhi::RenderPassDesc&) override {
    if (pass_ != PassKind::None) {
      return nullptr;
    }
    pass_ = PassKind::Render;
    return &render_;
  }
  rhi::ComputePass* begin_compute_pass() override {
    if (pass_ != PassKind::None) {
      return nullptr;
    }
    pass_ = PassKind::Compute;
    return &compute_;
  }

  PassKind active_pass() const {
    return pass_;
  }
  void reset() {
    pass_ = PassKind::None;
  }

private:
  struct DummyCopy final : rhi::CopyPass {
    DummyCommandBuffer& owner;
    explicit DummyCopy(DummyCommandBuffer& o) : owner(o) {}
    void upload_buffer(rhi::Buffer, uint64_t, std::span<const std::byte>) override {}
    void upload_texture(rhi::Texture, const rhi::TextureRegion&, std::span<const std::byte>, uint32_t) override {}
    void copy_buffer(rhi::Buffer, uint64_t, rhi::Buffer, uint64_t, uint64_t) override {}
    void copy_texture_to_buffer(rhi::Texture, const rhi::TextureRegion&, rhi::Buffer, uint64_t, uint32_t) override {}
    rhi::Readback readback_buffer(rhi::Buffer, uint64_t, uint64_t) override {
      return {};
    }
    void end() override {
      owner.pass_ = PassKind::None;
    }
  };
  struct DummyRender final : rhi::RenderPass {
    DummyCommandBuffer& owner;
    explicit DummyRender(DummyCommandBuffer& o) : owner(o) {}
    void bind_pipeline(rhi::GraphicsPipeline) override {}
    void bind_group(uint32_t, rhi::BindGroup, std::span<const uint32_t>) override {}
    void push_uniform(std::span<const std::byte>) override {}
    void bind_vertex_buffer(uint32_t, rhi::Buffer, uint64_t) override {}
    void bind_index_buffer(rhi::Buffer, rhi::IndexType, uint64_t) override {}
    void set_viewport(float, float, float, float, float, float) override {}
    void set_scissor(int32_t, int32_t, uint32_t, uint32_t) override {}
    void draw(uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void draw_indexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override {}
    void end() override {
      owner.pass_ = PassKind::None;
    }
  };
  struct DummyCompute final : rhi::ComputePass {
    DummyCommandBuffer& owner;
    explicit DummyCompute(DummyCommandBuffer& o) : owner(o) {}
    void bind_pipeline(rhi::ComputePipeline) override {}
    void bind_group(uint32_t, rhi::BindGroup, std::span<const uint32_t>) override {}
    void push_uniform(std::span<const std::byte>) override {}
    void dispatch(uint32_t, uint32_t, uint32_t) override {}
    void end() override {
      owner.pass_ = PassKind::None;
    }
  };

  PassKind pass_ = PassKind::None;
  DummyCopy copy_{*this};
  DummyRender render_{*this};
  DummyCompute compute_{*this};
};

class DummyDevice final : public rhi::Device {
public:
  rhi::Backend backend() const override {
    return rhi::Backend::Vulkan;
  }
  rhi::Surface create_surface(SDL_Window*) override {
    return rhi::Surface{1};
  }
  rhi::Error resize_surface(rhi::Surface, uint32_t, uint32_t) override {
    return rhi::Error::Ok;
  }
  rhi::Format surface_format(rhi::Surface) const override {
    return rhi::Format::BGRA8_SRGB;
  }
  void destroy(rhi::Surface) override {}

  rhi::Buffer create_buffer(const rhi::BufferDesc&) override {
    return {};
  }
  rhi::Texture create_texture(const rhi::TextureDesc&) override {
    return {};
  }
  rhi::Sampler create_sampler(const rhi::SamplerDesc&) override {
    return {};
  }
  rhi::Shader create_shader(const rhi::ShaderDesc&) override {
    return {};
  }
  rhi::BindGroupLayout create_bind_group_layout(const rhi::BindGroupLayoutDesc&) override {
    return {};
  }
  rhi::BindGroup create_bind_group(const rhi::BindGroupDesc&) override {
    return {};
  }
  rhi::GraphicsPipeline create_graphics_pipeline(const rhi::GraphicsPipelineDesc&) override {
    return {};
  }
  rhi::ComputePipeline create_compute_pipeline(const rhi::ComputePipelineDesc&) override {
    return {};
  }

  void destroy(rhi::Buffer) override {}
  void destroy(rhi::Texture) override {}
  void destroy(rhi::Sampler) override {}
  void destroy(rhi::Shader) override {}
  void destroy(rhi::BindGroupLayout) override {}
  void destroy(rhi::BindGroup) override {}
  void destroy(rhi::GraphicsPipeline) override {}
  void destroy(rhi::ComputePipeline) override {}
  void destroy(rhi::Readback) override {}

  rhi::CommandBuffer* acquire_command_buffer() override {
    if (cmd_active_) {
      return nullptr;
    }
    cmd_active_ = true;
    cmd_.reset();
    return &cmd_;
  }
  rhi::Fence submit(rhi::CommandBuffer* cmd) override {
    if (cmd != &cmd_ || !cmd_active_ || cmd_.active_pass() != DummyCommandBuffer::PassKind::None) {
      return {};
    }
    cmd_active_ = false;
    last_fence_ = rhi::Fence{++next_fence_};
    return last_fence_;
  }
  rhi::Error cancel(rhi::CommandBuffer* cmd) override {
    if (cmd != &cmd_ || !cmd_active_ || cmd_.active_pass() != DummyCommandBuffer::PassKind::None) {
      return rhi::Error::BadState;
    }
    cmd_active_ = false;
    return rhi::Error::Ok;
  }

  bool is_signaled(rhi::Fence fence) const override {
    return fence && fence == last_fence_;
  }
  void release(rhi::Fence fence) override {
    if (fence == last_fence_) {
      last_fence_ = {};
    }
  }
  rhi::ReadbackStatus poll_readback(rhi::Readback, rhi::ReadbackFn) override {
    return rhi::ReadbackStatus::BadHandle;
  }
  void tick() override {}

private:
  bool cmd_active_ = false;
  uint32_t next_fence_ = 0;
  rhi::Fence last_fence_{};
  DummyCommandBuffer cmd_;
};

} // namespace

TEST(rhi_cmd_state_test, command_buffer_pass_transitions_and_cancel) {
  DummyDevice device;

  rhi::CommandBuffer* cmd = device.acquire_command_buffer();
  ASSERT_NE(cmd, nullptr);
  EXPECT_EQ(device.acquire_command_buffer(), nullptr);

  rhi::CopyPass* copy = cmd->begin_copy_pass();
  ASSERT_NE(copy, nullptr);
  EXPECT_EQ(cmd->begin_render_pass({}), nullptr);
  EXPECT_EQ(cmd->begin_compute_pass(), nullptr);
  EXPECT_EQ(device.cancel(cmd), rhi::Error::BadState);
  EXPECT_FALSE(static_cast<bool>(device.submit(cmd)));
  copy->end();

  EXPECT_EQ(device.cancel(nullptr), rhi::Error::BadState);
  EXPECT_EQ(device.cancel(cmd), rhi::Error::Ok);
  EXPECT_EQ(device.cancel(cmd), rhi::Error::BadState);

  rhi::CommandBuffer* second = device.acquire_command_buffer();
  ASSERT_NE(second, nullptr);
  const rhi::Surface surface = device.create_surface(nullptr);
  const rhi::SwapchainImage swap = second->acquire_swapchain(surface);
  EXPECT_TRUE(static_cast<bool>(swap));

  rhi::RenderPass* render = second->begin_render_pass({});
  ASSERT_NE(render, nullptr);
  EXPECT_EQ(second->begin_copy_pass(), nullptr);
  render->end();

  rhi::ComputePass* compute = second->begin_compute_pass();
  ASSERT_NE(compute, nullptr);
  EXPECT_EQ(second->begin_render_pass({}), nullptr);
  compute->end();

  const rhi::Fence fence = device.submit(second);
  EXPECT_TRUE(static_cast<bool>(fence));
  EXPECT_TRUE(device.is_signaled(fence));
  EXPECT_EQ(device.cancel(second), rhi::Error::BadState);
  device.release(fence);
  EXPECT_FALSE(device.is_signaled(fence));
}
