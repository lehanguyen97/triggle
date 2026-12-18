#pragma once

#include <array>
#include <cstdint>

#include "rhi/rhi.h"

// Hand-authored ABI contract for shaders/quad.slang, checked by C++ assertions and offline artifacts.
namespace quad_shader {
inline constexpr const char* QUAD_VERTEX_ENTRY = "vertex_main";
inline constexpr const char* QUAD_FRAGMENT_ENTRY = "fragment_main";
inline constexpr uint32_t QUAD_GLOBAL_SET = 0;
inline constexpr uint32_t QUAD_GLOBAL_BINDING = 0;
inline constexpr uint32_t QUAD_GLOBAL_UBO_SIZE = 192;
inline constexpr uint32_t QUAD_GLOBAL_UBO_ALIGNMENT = 16;
inline constexpr uint32_t QUAD_GLOBAL_MATRIX_STRIDE = 16;
inline constexpr uint32_t QUAD_GLOBAL_VIEW_PROJ_OFFSET = 0;
inline constexpr uint32_t QUAD_GLOBAL_LIGHT_VP_OFFSET = 64;
inline constexpr uint32_t QUAD_GLOBAL_CAM_POS_OFFSET = 128;
inline constexpr uint32_t QUAD_GLOBAL_CAM_POS_PADDING_OFFSET = 140;
inline constexpr uint32_t QUAD_GLOBAL_LIGHT_DIR_OFFSET = 144;
inline constexpr uint32_t QUAD_GLOBAL_LIGHT_DIR_PADDING_OFFSET = 156;
inline constexpr uint32_t QUAD_GLOBAL_LIGHT_COLOR_OFFSET = 160;
inline constexpr uint32_t QUAD_GLOBAL_LIGHT_COLOR_PADDING_OFFSET = 172;
inline constexpr uint32_t QUAD_GLOBAL_AMBIENT_OFFSET = 176;
inline constexpr uint32_t QUAD_GLOBAL_AMBIENT_PADDING_OFFSET = 188;

inline constexpr std::array<rhi::BindingDesc, 1> QUAD_GLOBAL_BINDINGS = {{
  {
    QUAD_GLOBAL_BINDING,
    rhi::BindingType::UniformBuffer,
    rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment,
    rhi::TextureDimension::D2,
    rhi::TextureSampleType::Float,
    rhi::SamplerBindingType::Filtering,
    rhi::Format::Undefined,
    rhi::StorageAccess::WriteOnly,
  },
}};
} // namespace quad_shader
