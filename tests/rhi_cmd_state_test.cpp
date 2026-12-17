#include <gtest/gtest.h>

#include "rhi/vulkan/vk_state.h"

namespace {
using rhi::vulkan::CmdBindingState;
using rhi::vulkan::HandleTracker;

void bind_draw_state(CmdBindingState& state, RPipelineHandle pipeline, RGroupHandle global, RGroupHandle material,
  RBufferHandle vertex, RBufferHandle index) {
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.bind_group(0, global), RErr::Ok);
  EXPECT_EQ(state.bind_group(1, material), RErr::Ok);
  EXPECT_EQ(state.bind_vertex(vertex), RErr::Ok);
  EXPECT_EQ(state.bind_index(index), RErr::Ok);
}
} // namespace

TEST(rhi_cmd_state_test, cmd_binding_state) {
  HandleTracker handles;
  const RPipelineHandle pipeline = handles.allocate<RPipelineTag>();
  const RPipelineHandle other_pipeline = handles.allocate<RPipelineTag>();
  const RGroupHandle global = handles.allocate<RGroupTag>();
  const RGroupHandle material = handles.allocate<RGroupTag>();
  const RBufferHandle vertex = handles.allocate<RBufferTag>();
  const RBufferHandle index = handles.allocate<RBufferTag>();

  CmdBindingState state(handles);
  EXPECT_EQ(state.error(), RErr::Ok);
  EXPECT_EQ(state.pipeline(), RPipelineHandle{});
  EXPECT_EQ(state.groups()[0], RGroupHandle{});
  EXPECT_EQ(state.groups()[1], RGroupHandle{});
  EXPECT_EQ(state.vertex(), RBufferHandle{});
  EXPECT_EQ(state.index(), RBufferHandle{});
  EXPECT_EQ(state.validate_draw(), RErr::BadState);
  EXPECT_EQ(state.error(), RErr::BadState);
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::BadState);

  state.reset();
  EXPECT_EQ(state.error(), RErr::Ok);
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.pipeline(), pipeline);
  EXPECT_EQ(state.groups()[0], RGroupHandle{});
  EXPECT_EQ(state.groups()[1], RGroupHandle{});
  EXPECT_EQ(state.bind_group(0, global), RErr::Ok);
  EXPECT_EQ(state.bind_group(1, material), RErr::Ok);
  EXPECT_EQ(state.bind_vertex(vertex), RErr::Ok);
  EXPECT_EQ(state.bind_index(index), RErr::Ok);
  EXPECT_EQ(state.validate_draw(), RErr::Ok);
  EXPECT_EQ(state.error(), RErr::Ok);
  EXPECT_EQ(state.groups()[0], global);
  EXPECT_EQ(state.groups()[1], material);
  EXPECT_EQ(state.vertex(), vertex);
  EXPECT_EQ(state.index(), index);

  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.pipeline(), pipeline);
  EXPECT_EQ(state.groups()[0], RGroupHandle{});
  EXPECT_EQ(state.groups()[1], RGroupHandle{});
  EXPECT_EQ(state.vertex(), vertex);
  EXPECT_EQ(state.index(), index);
  EXPECT_EQ(state.validate_draw(), RErr::BadState);
  EXPECT_EQ(state.error(), RErr::BadState);
  EXPECT_EQ(state.bind_group(0, global), RErr::BadState);

  state.reset();
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.bind_group(0, global), RErr::Ok);
  EXPECT_EQ(state.bind_vertex(vertex), RErr::Ok);
  EXPECT_EQ(state.bind_index(index), RErr::Ok);
  EXPECT_EQ(state.groups()[1], RGroupHandle{});
  EXPECT_EQ(state.validate_draw(), RErr::Ok);

  CmdBindingState first(handles);
  CmdBindingState second(handles);
  bind_draw_state(first, pipeline, global, material, vertex, index);
  EXPECT_EQ(first.validate_draw(), RErr::Ok);
  EXPECT_EQ(second.error(), RErr::Ok);
  EXPECT_EQ(second.pipeline(), RPipelineHandle{});
  EXPECT_EQ(second.groups()[0], RGroupHandle{});
  EXPECT_EQ(second.groups()[1], RGroupHandle{});
  EXPECT_EQ(second.vertex(), RBufferHandle{});
  EXPECT_EQ(second.index(), RBufferHandle{});
  EXPECT_EQ(second.validate_draw(), RErr::BadState);
  EXPECT_EQ(first.error(), RErr::Ok);
  EXPECT_EQ(first.validate_draw(), RErr::Ok);

  EXPECT_EQ(first.bind_pipeline(other_pipeline), RErr::Ok);
  EXPECT_EQ(first.groups()[0], RGroupHandle{});
  EXPECT_EQ(first.groups()[1], RGroupHandle{});
  EXPECT_EQ(second.pipeline(), RPipelineHandle{});
  EXPECT_EQ(second.error(), RErr::BadState);
  second.reset();
  EXPECT_EQ(second.error(), RErr::Ok);
  EXPECT_EQ(second.bind_pipeline(other_pipeline), RErr::Ok);
  EXPECT_EQ(second.pipeline(), other_pipeline);
  EXPECT_EQ(first.pipeline(), other_pipeline);
  EXPECT_EQ(first.groups()[0], RGroupHandle{});
  EXPECT_EQ(second.groups()[0], RGroupHandle{});

  CmdBindingState invalid_group(handles);
  EXPECT_EQ(invalid_group.bind_group(2, global), RErr::BadState);
  EXPECT_EQ(invalid_group.error(), RErr::BadState);
  EXPECT_EQ(invalid_group.bind_group(0, global), RErr::BadState);

  CmdBindingState null_pipeline(handles);
  EXPECT_EQ(null_pipeline.bind_pipeline(RPipelineHandle{}), RErr::BadHandle);
  EXPECT_EQ(null_pipeline.error(), RErr::BadHandle);
  CmdBindingState null_group(handles);
  EXPECT_EQ(null_group.bind_group(0, RGroupHandle{}), RErr::BadHandle);
  EXPECT_EQ(null_group.error(), RErr::BadHandle);
  CmdBindingState null_vertex(handles);
  EXPECT_EQ(null_vertex.bind_vertex(RBufferHandle{}), RErr::BadHandle);
  EXPECT_EQ(null_vertex.error(), RErr::BadHandle);
  CmdBindingState null_index(handles);
  EXPECT_EQ(null_index.bind_index(RBufferHandle{}), RErr::BadHandle);
  EXPECT_EQ(null_index.error(), RErr::BadHandle);

  const RBufferHandle stale = handles.allocate<RBufferTag>();
  EXPECT_EQ(handles.retire(stale), RErr::Ok);
  CmdBindingState stale_bind(handles);
  EXPECT_EQ(stale_bind.bind_vertex(stale), RErr::BadHandle);
  EXPECT_EQ(stale_bind.error(), RErr::BadHandle);
  EXPECT_EQ(stale_bind.bind_index(index), RErr::BadHandle);

  const RBufferHandle stale_vertex = handles.allocate<RBufferTag>();
  CmdBindingState stale_draw(handles);
  bind_draw_state(stale_draw, pipeline, global, material, stale_vertex, index);
  EXPECT_EQ(stale_draw.validate_draw(), RErr::Ok);
  EXPECT_EQ(handles.retire(stale_vertex), RErr::Ok);
  EXPECT_EQ(stale_draw.validate_draw(), RErr::BadHandle);
  EXPECT_EQ(stale_draw.error(), RErr::BadHandle);
  EXPECT_EQ(stale_draw.bind_index(index), RErr::BadHandle);

  const RGroupHandle stale_material = handles.allocate<RGroupTag>();
  CmdBindingState stale_group_draw(handles);
  bind_draw_state(stale_group_draw, pipeline, global, stale_material, vertex, index);
  EXPECT_EQ(handles.retire(stale_material), RErr::Ok);
  EXPECT_EQ(stale_group_draw.validate_draw(), RErr::BadHandle);
  EXPECT_EQ(stale_group_draw.error(), RErr::BadHandle);
}

namespace {

class DummyCmd final : public Cmd {
public:
  void begin_render_pass(const RPassDesc&) override {}
  void bind_pipeline(RPipelineHandle) override {}
  void bind_group(uint8_t, RGroupHandle) override {}
  void bind_vertex(RBufferHandle) override {}
  void bind_index(RBufferHandle) override {}
  void push_vertex_uniform(uint8_t, const void*, size_t) override {}
  void push_fragment_uniform(uint8_t, const void*, size_t) override {}
  void draw_indexed(uint32_t, uint32_t, uint32_t) override {}
  void end_pass() override {}
};

class DummyDevice final : public Device {
public:
  RDeviceState state() const override {
    return state_;
  }
  RErr init(void* sdl_window) override {
    if (sdl_window == nullptr) {
      state_ = RDeviceState::Failed;
      return RErr::BadState;
    }
    state_ = RDeviceState::Pending;
    return RErr::Ok;
  }
  void tick() override {
    if (state_ == RDeviceState::Pending) {
      state_ = RDeviceState::Ready;
    }
  }
  RErr resize(uint32_t, uint32_t) override {
    return RErr::Ok;
  }
  RBufferHandle create_buffer(const RBufferDesc&) override {
    return {};
  }
  RTextureHandle create_texture(const RTextureDesc&) override {
    return {};
  }
  RSamplerHandle create_sampler(const RSamplerDesc&) override {
    return {};
  }
  RShaderHandle create_shader(const RShaderBlob&, const RShaderLayout&) override {
    return {};
  }
  RPipelineHandle create_pipeline(const RPipelineDesc&) override {
    return {};
  }
  RGroupHandle create_group(uint8_t, const RGroupResource*, size_t) override {
    return {};
  }
  RErr upload_buffer(RBufferHandle, size_t, const void*, size_t) override {
    return RErr::Ok;
  }
  RErr upload_texture(RTextureHandle, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, const void*) override {
    return RErr::Ok;
  }
  RErr destroy(RResourceHandle) override {
    return RErr::Ok;
  }
  Cmd* acquire_cmd() override {
    if (state_ != RDeviceState::Ready || cmd_active_) {
      return nullptr;
    }
    cmd_active_ = true;
    return &cmd_;
  }
  bool acquire_swapchain(RTextureHandle* out) override {
    if (out == nullptr || !cmd_active_) {
      return false;
    }
    *out = RTextureHandle{1};
    return true;
  }
  RErr submit(Cmd* cmd) override {
    if (cmd != &cmd_ || !cmd_active_) {
      return RErr::BadState;
    }
    cmd_active_ = false;
    return RErr::Ok;
  }
  RErr cancel(Cmd* cmd) override {
    if (cmd != &cmd_ || !cmd_active_) {
      return RErr::BadState;
    }
    cmd_active_ = false;
    return RErr::Ok;
  }
  RErr present() override {
    return RErr::Ok;
  }

private:
  RDeviceState state_ = RDeviceState::Idle;
  bool cmd_active_ = false;
  DummyCmd cmd_;
};

} // namespace

TEST(rhi_cmd_state_test, device_state_and_cancel) {
  DummyDevice failed_device;
  EXPECT_EQ(failed_device.state(), RDeviceState::Idle);
  EXPECT_EQ(failed_device.init(nullptr), RErr::BadState);
  EXPECT_EQ(failed_device.state(), RDeviceState::Failed);

  DummyDevice device;
  int dummy_window = 0;
  EXPECT_EQ(device.state(), RDeviceState::Idle);
  EXPECT_EQ(device.init(&dummy_window), RErr::Ok);
  EXPECT_EQ(device.state(), RDeviceState::Pending);
  EXPECT_EQ(device.acquire_cmd(), nullptr);

  device.tick();
  EXPECT_EQ(device.state(), RDeviceState::Ready);

  Cmd* cmd = device.acquire_cmd();
  ASSERT_NE(cmd, nullptr);
  EXPECT_EQ(device.acquire_cmd(), nullptr);
  EXPECT_EQ(device.cancel(nullptr), RErr::BadState);
  EXPECT_EQ(device.cancel(cmd), RErr::Ok);
  EXPECT_EQ(device.cancel(cmd), RErr::BadState);

  Cmd* second = device.acquire_cmd();
  ASSERT_NE(second, nullptr);
  RTextureHandle swapchain{};
  EXPECT_TRUE(device.acquire_swapchain(&swapchain));
  EXPECT_TRUE(static_cast<bool>(swapchain));
  EXPECT_EQ(device.submit(second), RErr::Ok);
  EXPECT_EQ(device.cancel(second), RErr::BadState);
  EXPECT_EQ(device.get_index(RBufferHandle{1}), -1);
}
