#include <gtest/gtest.h>

#include "rhi/vulkan/vk_state.h"

namespace {
using rhi::vulkan::CmdBindingState;
using rhi::vulkan::HandleTracker;

void bind_draw_state(CmdBindingState& state, RHandle pipeline, RHandle global, RHandle material, RHandle vertex,
  RHandle index) {
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.bind_group(0, global), RErr::Ok);
  EXPECT_EQ(state.bind_group(1, material), RErr::Ok);
  EXPECT_EQ(state.bind_vertex(vertex), RErr::Ok);
  EXPECT_EQ(state.bind_index(index), RErr::Ok);
}
} // namespace

TEST(rhi_cmd_state_test, cmd_binding_state) {
  HandleTracker handles;
  const RHandle pipeline = handles.allocate();
  const RHandle other_pipeline = handles.allocate();
  const RHandle global = handles.allocate();
  const RHandle material = handles.allocate();
  const RHandle vertex = handles.allocate();
  const RHandle index = handles.allocate();

  CmdBindingState state(handles);
  EXPECT_EQ(state.error(), RErr::Ok);
  EXPECT_EQ(state.pipeline(), 0);
  EXPECT_EQ(state.groups()[0], 0);
  EXPECT_EQ(state.groups()[1], 0);
  EXPECT_EQ(state.vertex(), 0);
  EXPECT_EQ(state.index(), 0);
  EXPECT_EQ(state.validate_draw(), RErr::BadState);
  EXPECT_EQ(state.error(), RErr::BadState);
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::BadState);

  state.reset();
  EXPECT_EQ(state.error(), RErr::Ok);
  EXPECT_EQ(state.bind_pipeline(pipeline), RErr::Ok);
  EXPECT_EQ(state.pipeline(), pipeline);
  EXPECT_EQ(state.groups()[0], 0);
  EXPECT_EQ(state.groups()[1], 0);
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
  EXPECT_EQ(state.groups()[0], 0);
  EXPECT_EQ(state.groups()[1], 0);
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
  EXPECT_EQ(state.groups()[1], 0);
  EXPECT_EQ(state.validate_draw(), RErr::Ok);

  CmdBindingState first(handles);
  CmdBindingState second(handles);
  bind_draw_state(first, pipeline, global, material, vertex, index);
  EXPECT_EQ(first.validate_draw(), RErr::Ok);
  EXPECT_EQ(second.error(), RErr::Ok);
  EXPECT_EQ(second.pipeline(), 0);
  EXPECT_EQ(second.groups()[0], 0);
  EXPECT_EQ(second.groups()[1], 0);
  EXPECT_EQ(second.vertex(), 0);
  EXPECT_EQ(second.index(), 0);
  EXPECT_EQ(second.validate_draw(), RErr::BadState);
  EXPECT_EQ(first.error(), RErr::Ok);
  EXPECT_EQ(first.validate_draw(), RErr::Ok);

  EXPECT_EQ(first.bind_pipeline(other_pipeline), RErr::Ok);
  EXPECT_EQ(first.groups()[0], 0);
  EXPECT_EQ(first.groups()[1], 0);
  EXPECT_EQ(second.pipeline(), 0);
  EXPECT_EQ(second.error(), RErr::BadState);
  second.reset();
  EXPECT_EQ(second.error(), RErr::Ok);
  EXPECT_EQ(second.bind_pipeline(other_pipeline), RErr::Ok);
  EXPECT_EQ(second.pipeline(), other_pipeline);
  EXPECT_EQ(first.pipeline(), other_pipeline);
  EXPECT_EQ(first.groups()[0], 0);
  EXPECT_EQ(second.groups()[0], 0);

  CmdBindingState invalid_group(handles);
  EXPECT_EQ(invalid_group.bind_group(2, global), RErr::BadState);
  EXPECT_EQ(invalid_group.error(), RErr::BadState);
  EXPECT_EQ(invalid_group.bind_group(0, global), RErr::BadState);

  CmdBindingState null_pipeline(handles);
  EXPECT_EQ(null_pipeline.bind_pipeline(0), RErr::BadHandle);
  EXPECT_EQ(null_pipeline.error(), RErr::BadHandle);
  CmdBindingState null_group(handles);
  EXPECT_EQ(null_group.bind_group(0, 0), RErr::BadHandle);
  EXPECT_EQ(null_group.error(), RErr::BadHandle);
  CmdBindingState null_vertex(handles);
  EXPECT_EQ(null_vertex.bind_vertex(0), RErr::BadHandle);
  EXPECT_EQ(null_vertex.error(), RErr::BadHandle);
  CmdBindingState null_index(handles);
  EXPECT_EQ(null_index.bind_index(0), RErr::BadHandle);
  EXPECT_EQ(null_index.error(), RErr::BadHandle);

  const RHandle stale = handles.allocate();
  EXPECT_EQ(handles.retire(stale), RErr::Ok);
  CmdBindingState stale_bind(handles);
  EXPECT_EQ(stale_bind.bind_vertex(stale), RErr::BadHandle);
  EXPECT_EQ(stale_bind.error(), RErr::BadHandle);
  EXPECT_EQ(stale_bind.bind_index(index), RErr::BadHandle);

  const RHandle stale_vertex = handles.allocate();
  CmdBindingState stale_draw(handles);
  bind_draw_state(stale_draw, pipeline, global, material, stale_vertex, index);
  EXPECT_EQ(stale_draw.validate_draw(), RErr::Ok);
  EXPECT_EQ(handles.retire(stale_vertex), RErr::Ok);
  EXPECT_EQ(stale_draw.validate_draw(), RErr::BadHandle);
  EXPECT_EQ(stale_draw.error(), RErr::BadHandle);
  EXPECT_EQ(stale_draw.bind_index(index), RErr::BadHandle);

  const RHandle stale_material = handles.allocate();
  CmdBindingState stale_group_draw(handles);
  bind_draw_state(stale_group_draw, pipeline, global, stale_material, vertex, index);
  EXPECT_EQ(handles.retire(stale_material), RErr::Ok);
  EXPECT_EQ(stale_group_draw.validate_draw(), RErr::BadHandle);
  EXPECT_EQ(stale_group_draw.error(), RErr::BadHandle);
}
