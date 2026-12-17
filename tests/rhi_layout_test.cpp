#include <gtest/gtest.h>

#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "rhi/rhi.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

TEST(rhi_layout_test, rhi_layout) {
  EXPECT_EQ(RHI_CMD_VERSION, 2);

  EXPECT_TRUE(std::is_standard_layout_v<PncVertex>);
  EXPECT_TRUE(std::is_trivially_copyable_v<PncVertex>);
  EXPECT_EQ(sizeof(PncVertex), 40);
  EXPECT_EQ(alignof(PncVertex), alignof(float));
  EXPECT_EQ(sizeof(PncVertex::position), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PncVertex::normal), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PncVertex::color), 4 * sizeof(float));
  EXPECT_EQ(offsetof(PncVertex, position), 0);
  EXPECT_EQ(offsetof(PncVertex, normal), 12);
  EXPECT_EQ(offsetof(PncVertex, color), 24);
  EXPECT_EQ(PNC_VERTEX_STRIDE, 40);

  EXPECT_TRUE(std::is_standard_layout_v<PnuvVertex>);
  EXPECT_TRUE(std::is_trivially_copyable_v<PnuvVertex>);
  EXPECT_EQ(sizeof(PnuvVertex), 32);
  EXPECT_EQ(alignof(PnuvVertex), alignof(float));
  EXPECT_EQ(sizeof(PnuvVertex::position), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PnuvVertex::normal), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PnuvVertex::uv), 2 * sizeof(float));
  EXPECT_EQ(offsetof(PnuvVertex, position), 0);
  EXPECT_EQ(offsetof(PnuvVertex, normal), 12);
  EXPECT_EQ(offsetof(PnuvVertex, uv), 24);
  EXPECT_EQ(PNUV_VERTEX_STRIDE, 32);

  EXPECT_TRUE(std::is_standard_layout_v<uint16_t>);
  EXPECT_TRUE(std::is_trivially_copyable_v<uint16_t>);
  EXPECT_EQ(sizeof(uint16_t), 2);

  EXPECT_TRUE(std::is_standard_layout_v<QuadGlobalUniform>);
  EXPECT_TRUE(std::is_trivially_copyable_v<QuadGlobalUniform>);
  EXPECT_EQ(sizeof(QuadGlobalUniform), 192);
  EXPECT_EQ(alignof(QuadGlobalUniform), 16);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_UBO_SIZE, 192);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_UBO_ALIGNMENT, 16);
  EXPECT_EQ(sizeof(QuadGlobalUniform), quad_shader::QUAD_GLOBAL_UBO_SIZE);
  EXPECT_EQ(alignof(QuadGlobalUniform), quad_shader::QUAD_GLOBAL_UBO_ALIGNMENT);
  EXPECT_EQ(offsetof(QuadGlobalUniform, view_proj), 0);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_vp), 64);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos), 128);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos_padding), 140);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir), 144);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir_padding), 156);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color), 160);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color_padding), 172);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient), 176);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient_padding), 188);
  EXPECT_EQ(offsetof(QuadGlobalUniform, view_proj), quad_shader::QUAD_GLOBAL_VIEW_PROJ_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_vp), quad_shader::QUAD_GLOBAL_LIGHT_VP_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos), quad_shader::QUAD_GLOBAL_CAM_POS_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos_padding), quad_shader::QUAD_GLOBAL_CAM_POS_PADDING_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir), quad_shader::QUAD_GLOBAL_LIGHT_DIR_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir_padding), quad_shader::QUAD_GLOBAL_LIGHT_DIR_PADDING_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color), quad_shader::QUAD_GLOBAL_LIGHT_COLOR_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color_padding), quad_shader::QUAD_GLOBAL_LIGHT_COLOR_PADDING_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient), quad_shader::QUAD_GLOBAL_AMBIENT_OFFSET);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient_padding), quad_shader::QUAD_GLOBAL_AMBIENT_PADDING_OFFSET);

  EXPECT_EQ(quad_shader::QUAD_GLOBAL_SET, 0);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_BINDING, 0);
  EXPECT_EQ(quad_shader::QUAD_LAYOUT.groups[0].slot_count, 0);
  EXPECT_EQ(quad_shader::QUAD_LAYOUT.groups[1].slot_count, 0);

  const RPipelineDesc desc = make_quad_pipeline_desc(RShaderHandle{123});
  EXPECT_EQ(desc.shader, RShaderHandle{123});
  EXPECT_EQ(desc.stride, 40);
  EXPECT_EQ(desc.attr_count, 3);
  EXPECT_EQ(desc.attrs[0].slot, 0);
  EXPECT_EQ(desc.attrs[0].fmt, 2);
  EXPECT_EQ(desc.attrs[1].slot, 1);
  EXPECT_EQ(desc.attrs[1].fmt, 2);
  EXPECT_EQ(desc.attrs[2].slot, 2);
  EXPECT_EQ(desc.attrs[2].fmt, 3);
  EXPECT_FALSE(desc.depth_test);
  EXPECT_FALSE(desc.depth_write);
  EXPECT_EQ(desc.cull, 0);
  EXPECT_FALSE(desc.blend);
  EXPECT_FALSE(desc.double_sided);
}
