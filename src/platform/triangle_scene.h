#pragma once

#include "platform/quad_types.h"

#include <array>
#include <cstdint>

// Canonical M1 triangle scene shared by the app draw and the pixel tests.
// CLEAR_COLOR is the linear value handed to the backend; CLEAR_COLOR_RGBA8 is
// its sRGB-encoded 8-bit form, used by the readback blank-frame sanity check.
// Keep the two in sync if the clear color changes.
namespace triangle_scene {

inline constexpr std::array<float, 4> CLEAR_COLOR{0.02F, 0.02F, 0.04F, 1.0F};
inline constexpr std::array<uint8_t, 4> CLEAR_COLOR_RGBA8{39, 39, 56, 255};

inline constexpr std::array<std::array<float, 2>, 3> VERTEX_POSITIONS{{
  {-0.75F, -0.5F},
  {0.75F, -0.5F},
  {0.0F, 0.75F},
}};

inline constexpr std::array<std::array<float, 4>, 3> VERTEX_COLORS{{
  {1.0F, 0.0F, 0.0F, 1.0F},
  {0.0F, 1.0F, 0.0F, 1.0F},
  {0.0F, 0.0F, 1.0F, 1.0F},
}};

inline constexpr std::array<float, 3> VERTEX_NORMALS{0.0F, 0.0F, 1.0F};

inline constexpr std::array<uint16_t, 3> INDICES{0, 1, 2};

inline constexpr std::array<PncVertex, 3> VERTICES{{
  PncVertex{
    {VERTEX_POSITIONS[0][0], VERTEX_POSITIONS[0][1], 0.0F},
    {VERTEX_NORMALS[0], VERTEX_NORMALS[1], VERTEX_NORMALS[2]},
    {VERTEX_COLORS[0][0], VERTEX_COLORS[0][1], VERTEX_COLORS[0][2], VERTEX_COLORS[0][3]},
  },
  PncVertex{
    {VERTEX_POSITIONS[1][0], VERTEX_POSITIONS[1][1], 0.0F},
    {VERTEX_NORMALS[0], VERTEX_NORMALS[1], VERTEX_NORMALS[2]},
    {VERTEX_COLORS[1][0], VERTEX_COLORS[1][1], VERTEX_COLORS[1][2], VERTEX_COLORS[1][3]},
  },
  PncVertex{
    {VERTEX_POSITIONS[2][0], VERTEX_POSITIONS[2][1], 0.0F},
    {VERTEX_NORMALS[0], VERTEX_NORMALS[1], VERTEX_NORMALS[2]},
    {VERTEX_COLORS[2][0], VERTEX_COLORS[2][1], VERTEX_COLORS[2][2], VERTEX_COLORS[2][3]},
  },
}};

inline constexpr QuadGlobalUniform make_global_uniform() {
  QuadGlobalUniform global_uniform{};
  for (uint32_t index = 0; index < 4; ++index) {
    global_uniform.view_proj[index * 5] = 1.0F;
    global_uniform.light_vp[index * 5] = 1.0F;
  }
  return global_uniform;
}

} // namespace triangle_scene
