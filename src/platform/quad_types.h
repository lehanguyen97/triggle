#pragma once

#include "platform/quad_layout.h"
#include "rhi/rhi.h"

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

inline RPipelineDesc make_quad_pipeline_desc(RShaderHandle shader) {
  RPipelineDesc desc{};
  desc.shader = shader;
  desc.stride = static_cast<uint32_t>(PNC_VERTEX_STRIDE);
  desc.attrs[0] = {0, 2};
  desc.attrs[1] = {1, 2};
  desc.attrs[2] = {2, 3};
  desc.attr_count = 3;
  desc.depth_test = false;
  desc.depth_write = false;
  desc.cull = 0;
  desc.blend = false;
  desc.double_sided = false;
  return desc;
}
