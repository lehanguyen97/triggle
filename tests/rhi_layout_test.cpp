#include <gtest/gtest.h>

#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "rhi/rhi.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

TEST(rhi_layout_test, rhi_layout) {
  EXPECT_EQ(rhi::MAX_BIND_GROUPS, 4u);
  EXPECT_EQ(rhi::MAX_PUSH_UNIFORM_SIZE, 128u);
  EXPECT_EQ(rhi::SPIRV_MAGIC, 0x07230203u);

  EXPECT_TRUE(std::is_standard_layout_v<PncVertex>);
  EXPECT_TRUE(std::is_trivially_copyable_v<PncVertex>);
  EXPECT_EQ(sizeof(PncVertex), 40u);
  EXPECT_EQ(alignof(PncVertex), alignof(float));
  EXPECT_EQ(sizeof(PncVertex::position), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PncVertex::normal), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PncVertex::color), 4 * sizeof(float));
  EXPECT_EQ(offsetof(PncVertex, position), 0u);
  EXPECT_EQ(offsetof(PncVertex, normal), 12u);
  EXPECT_EQ(offsetof(PncVertex, color), 24u);
  EXPECT_EQ(PNC_VERTEX_STRIDE, 40u);

  EXPECT_TRUE(std::is_standard_layout_v<PnuvVertex>);
  EXPECT_TRUE(std::is_trivially_copyable_v<PnuvVertex>);
  EXPECT_EQ(sizeof(PnuvVertex), 32u);
  EXPECT_EQ(alignof(PnuvVertex), alignof(float));
  EXPECT_EQ(sizeof(PnuvVertex::position), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PnuvVertex::normal), 3 * sizeof(float));
  EXPECT_EQ(sizeof(PnuvVertex::uv), 2 * sizeof(float));
  EXPECT_EQ(offsetof(PnuvVertex, position), 0u);
  EXPECT_EQ(offsetof(PnuvVertex, normal), 12u);
  EXPECT_EQ(offsetof(PnuvVertex, uv), 24u);
  EXPECT_EQ(PNUV_VERTEX_STRIDE, 32u);

  EXPECT_TRUE(std::is_standard_layout_v<uint16_t>);
  EXPECT_TRUE(std::is_trivially_copyable_v<uint16_t>);
  EXPECT_EQ(sizeof(uint16_t), 2u);

  EXPECT_TRUE(std::is_standard_layout_v<QuadGlobalUniform>);
  EXPECT_TRUE(std::is_trivially_copyable_v<QuadGlobalUniform>);
  EXPECT_EQ(sizeof(QuadGlobalUniform), 192u);
  EXPECT_EQ(alignof(QuadGlobalUniform), 16u);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_UBO_SIZE, 192u);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_UBO_ALIGNMENT, 16u);
  EXPECT_EQ(sizeof(QuadGlobalUniform), quad_shader::QUAD_GLOBAL_UBO_SIZE);
  EXPECT_EQ(alignof(QuadGlobalUniform), quad_shader::QUAD_GLOBAL_UBO_ALIGNMENT);
  EXPECT_EQ(offsetof(QuadGlobalUniform, view_proj), 0u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_vp), 64u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos), 128u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, cam_pos_padding), 140u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir), 144u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_dir_padding), 156u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color), 160u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, light_color_padding), 172u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient), 176u);
  EXPECT_EQ(offsetof(QuadGlobalUniform, ambient_padding), 188u);

  EXPECT_EQ(quad_shader::QUAD_GLOBAL_SET, 0u);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_BINDING, 0u);
  ASSERT_EQ(quad_shader::QUAD_GLOBAL_BINDINGS.size(), 1u);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_BINDINGS[0].binding, 0u);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_BINDINGS[0].type, rhi::BindingType::UniformBuffer);
  EXPECT_EQ(quad_shader::QUAD_GLOBAL_BINDINGS[0].visibility, rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment);

  const QuadPipelineDesc cfg =
    make_quad_pipeline_desc(rhi::Shader{123}, rhi::BindGroupLayout{45}, rhi::Format::BGRA8_SRGB);
  const rhi::GraphicsPipelineDesc desc = cfg.desc();
  EXPECT_EQ(desc.vertex_shader, rhi::Shader{123});
  EXPECT_EQ(desc.fragment_shader, rhi::Shader{123});
  EXPECT_STREQ(desc.vertex_entry, quad_shader::QUAD_VERTEX_ENTRY);
  EXPECT_STREQ(desc.fragment_entry, quad_shader::QUAD_FRAGMENT_ENTRY);
  ASSERT_EQ(desc.vertex_layouts.size(), 1u);
  EXPECT_EQ(desc.vertex_layouts[0].stride, 40u);
  EXPECT_EQ(desc.vertex_layouts[0].step_mode, rhi::VertexStepMode::Vertex);
  ASSERT_EQ(desc.vertex_layouts[0].attributes.size(), 3u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[0].location, 0u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[0].format, rhi::VertexFormat::Float32x3);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[0].offset, 0u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[1].location, 1u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[1].format, rhi::VertexFormat::Float32x3);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[1].offset, 12u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[2].location, 2u);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[2].format, rhi::VertexFormat::Float32x4);
  EXPECT_EQ(desc.vertex_layouts[0].attributes[2].offset, 24u);
  ASSERT_EQ(desc.bind_group_layouts.size(), 1u);
  EXPECT_EQ(desc.bind_group_layouts[0], rhi::BindGroupLayout{45});
  ASSERT_EQ(desc.color_targets.size(), 1u);
  EXPECT_EQ(desc.color_targets[0].format, rhi::Format::BGRA8_SRGB);
  EXPECT_FALSE(desc.color_targets[0].blend.enabled);
  EXPECT_FALSE(desc.depth_stencil.depth_test);
  EXPECT_FALSE(desc.depth_stencil.depth_write);
  EXPECT_EQ(desc.raster.cull, rhi::CullMode::None);
}
