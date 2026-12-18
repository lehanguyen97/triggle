#pragma once

#include "platform/quad_layout.h"
#include "rhi/rhi.h"

#include <array>
#include <cstddef>
#include <cstdint>

struct PncVertex {
  float position[3];
  float normal[3];
  float color[4];
};

struct PnuvVertex {
  float position[3];
  float normal[3];
  float uv[2];
};

inline constexpr std::size_t PNC_POSITION_OFFSET = 0;
inline constexpr std::size_t PNC_NORMAL_OFFSET = 12;
inline constexpr std::size_t PNC_COLOR_OFFSET = 24;
inline constexpr std::size_t PNC_VERTEX_STRIDE = 40;

inline constexpr std::size_t PNUV_POSITION_OFFSET = 0;
inline constexpr std::size_t PNUV_NORMAL_OFFSET = 12;
inline constexpr std::size_t PNUV_UV_OFFSET = 24;
inline constexpr std::size_t PNUV_VERTEX_STRIDE = 32;

static_assert(sizeof(PncVertex) == PNC_VERTEX_STRIDE);
static_assert(alignof(PncVertex) == alignof(float));
static_assert(offsetof(PncVertex, position) == PNC_POSITION_OFFSET);
static_assert(offsetof(PncVertex, normal) == PNC_NORMAL_OFFSET);
static_assert(offsetof(PncVertex, color) == PNC_COLOR_OFFSET);

static_assert(sizeof(PnuvVertex) == PNUV_VERTEX_STRIDE);
static_assert(alignof(PnuvVertex) == alignof(float));
static_assert(offsetof(PnuvVertex, position) == PNUV_POSITION_OFFSET);
static_assert(offsetof(PnuvVertex, normal) == PNUV_NORMAL_OFFSET);
static_assert(offsetof(PnuvVertex, uv) == PNUV_UV_OFFSET);

struct alignas(16) QuadGlobalUniform {
  float view_proj[16];
  float light_vp[16];
  float cam_pos[3];
  float cam_pos_padding;
  float light_dir[3];
  float light_dir_padding;
  float light_color[3];
  float light_color_padding;
  float ambient[3];
  float ambient_padding;
};

static_assert(offsetof(QuadGlobalUniform, view_proj) == quad_shader::QUAD_GLOBAL_VIEW_PROJ_OFFSET);
static_assert(offsetof(QuadGlobalUniform, light_vp) == quad_shader::QUAD_GLOBAL_LIGHT_VP_OFFSET);
static_assert(offsetof(QuadGlobalUniform, cam_pos) == quad_shader::QUAD_GLOBAL_CAM_POS_OFFSET);
static_assert(offsetof(QuadGlobalUniform, cam_pos_padding) == quad_shader::QUAD_GLOBAL_CAM_POS_PADDING_OFFSET);
static_assert(offsetof(QuadGlobalUniform, light_dir) == quad_shader::QUAD_GLOBAL_LIGHT_DIR_OFFSET);
static_assert(offsetof(QuadGlobalUniform, light_dir_padding) == quad_shader::QUAD_GLOBAL_LIGHT_DIR_PADDING_OFFSET);
static_assert(offsetof(QuadGlobalUniform, light_color) == quad_shader::QUAD_GLOBAL_LIGHT_COLOR_OFFSET);
static_assert(offsetof(QuadGlobalUniform, light_color_padding) == quad_shader::QUAD_GLOBAL_LIGHT_COLOR_PADDING_OFFSET);
static_assert(offsetof(QuadGlobalUniform, ambient) == quad_shader::QUAD_GLOBAL_AMBIENT_OFFSET);
static_assert(offsetof(QuadGlobalUniform, ambient_padding) == quad_shader::QUAD_GLOBAL_AMBIENT_PADDING_OFFSET);
static_assert(sizeof(QuadGlobalUniform) == 192);
static_assert(sizeof(QuadGlobalUniform) == quad_shader::QUAD_GLOBAL_UBO_SIZE);
static_assert(alignof(QuadGlobalUniform) == 16);
static_assert(alignof(QuadGlobalUniform) == quad_shader::QUAD_GLOBAL_UBO_ALIGNMENT);

inline constexpr std::array<rhi::VertexAttribute, 3> QUAD_VERTEX_ATTRIBUTES = {{
  {0, rhi::VertexFormat::Float32x3, static_cast<uint32_t>(PNC_POSITION_OFFSET)},
  {1, rhi::VertexFormat::Float32x3, static_cast<uint32_t>(PNC_NORMAL_OFFSET)},
  {2, rhi::VertexFormat::Float32x4, static_cast<uint32_t>(PNC_COLOR_OFFSET)},
}};

inline constexpr std::array<rhi::VertexBufferLayout, 1> QUAD_VERTEX_LAYOUTS = {{
  {
    static_cast<uint32_t>(PNC_VERTEX_STRIDE),
    rhi::VertexStepMode::Vertex,
    QUAD_VERTEX_ATTRIBUTES,
  },
}};

// Owns the span-backed arrays referenced by the returned GraphicsPipelineDesc.
struct QuadPipelineDesc {
  rhi::Shader shader{};
  std::array<rhi::BindGroupLayout, 1> bind_group_layouts{};
  std::array<rhi::ColorTargetDesc, 1> color_targets{};

  rhi::GraphicsPipelineDesc desc() const {
    rhi::GraphicsPipelineDesc out{};
    out.vertex_shader = shader;
    out.fragment_shader = shader;
    out.vertex_entry = quad_shader::QUAD_VERTEX_ENTRY;
    out.fragment_entry = quad_shader::QUAD_FRAGMENT_ENTRY;
    out.vertex_layouts = QUAD_VERTEX_LAYOUTS;
    out.bind_group_layouts = bind_group_layouts;
    out.color_targets = color_targets;
    out.depth_stencil.format = rhi::Format::Undefined;
    out.depth_stencil.depth_test = false;
    out.depth_stencil.depth_write = false;
    out.raster.cull = rhi::CullMode::None;
    return out;
  }
};

inline QuadPipelineDesc make_quad_pipeline_desc(
  rhi::Shader shader, rhi::BindGroupLayout global_layout, rhi::Format color_format) {
  QuadPipelineDesc cfg{};
  cfg.shader = shader;
  cfg.bind_group_layouts[0] = global_layout;
  cfg.color_targets[0].format = color_format;
  cfg.color_targets[0].blend.enabled = false;
  return cfg;
}
