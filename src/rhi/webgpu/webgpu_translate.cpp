#include "rhi/webgpu/webgpu_translate.h"

#include <cstring>

namespace rhi::webgpu {

uint64_t align_up_u64(uint64_t value, uint64_t alignment) {
  return (value + alignment - 1u) & ~(alignment - 1u);
}

uint32_t align_up_u32(uint32_t value, uint32_t alignment) {
  return (value + alignment - 1u) & ~(alignment - 1u);
}

WGPUStringView to_wgpu_string(const char* text) {
  if (text == nullptr) {
    return WGPU_STRING_VIEW_INIT;
  }
  return WGPUStringView{text, WGPU_STRLEN};
}

bool is_spirv_binary(std::span<const std::byte> code) {
  if (code.size() < sizeof(uint32_t)) {
    return false;
  }
  uint32_t magic = 0;
  std::memcpy(&magic, code.data(), sizeof(magic));
  return magic == SPIRV_MAGIC;
}

WGPUTextureFormat rhi_format_to_wgpu(Format format) {
  switch (format) {
  case Format::RGBA8_UNORM:
    return WGPUTextureFormat_RGBA8Unorm;
  case Format::RGBA8_SRGB:
    return WGPUTextureFormat_RGBA8UnormSrgb;
  case Format::BGRA8_UNORM:
    return WGPUTextureFormat_BGRA8Unorm;
  case Format::BGRA8_SRGB:
    return WGPUTextureFormat_BGRA8UnormSrgb;
  case Format::RGBA16F:
    return WGPUTextureFormat_RGBA16Float;
  case Format::R32F:
    return WGPUTextureFormat_R32Float;
  case Format::D32F:
    return WGPUTextureFormat_Depth32Float;
  case Format::D24_S8:
    return WGPUTextureFormat_Depth24PlusStencil8;
  case Format::BC7_SRGB:
    return WGPUTextureFormat_BC7RGBAUnormSrgb;
  case Format::Undefined:
    return WGPUTextureFormat_Undefined;
  }
  return WGPUTextureFormat_Undefined;
}

Format wgpu_format_to_rhi(WGPUTextureFormat format) {
  switch (format) {
  case WGPUTextureFormat_RGBA8Unorm:
    return Format::RGBA8_UNORM;
  case WGPUTextureFormat_RGBA8UnormSrgb:
    return Format::RGBA8_SRGB;
  case WGPUTextureFormat_BGRA8Unorm:
    return Format::BGRA8_UNORM;
  case WGPUTextureFormat_BGRA8UnormSrgb:
    return Format::BGRA8_SRGB;
  case WGPUTextureFormat_RGBA16Float:
    return Format::RGBA16F;
  case WGPUTextureFormat_R32Float:
    return Format::R32F;
  case WGPUTextureFormat_Depth32Float:
    return Format::D32F;
  case WGPUTextureFormat_Depth24PlusStencil8:
    return Format::D24_S8;
  case WGPUTextureFormat_BC7RGBAUnormSrgb:
    return Format::BC7_SRGB;
  default:
    return Format::Undefined;
  }
}

uint32_t bytes_per_pixel(Format format) {
  switch (format) {
  case Format::RGBA8_UNORM:
  case Format::RGBA8_SRGB:
  case Format::BGRA8_UNORM:
  case Format::BGRA8_SRGB:
  case Format::R32F:
  case Format::D32F:
  case Format::D24_S8:
    return 4;
  case Format::RGBA16F:
    return 8;
  case Format::BC7_SRGB:
  case Format::Undefined:
    return 0;
  }
  return 0;
}

WGPUBufferUsage buffer_usage_to_wgpu(BufferUsage usage) {
  WGPUBufferUsage flags = WGPUBufferUsage_None;
  if (has_flag(usage, BufferUsage::Vertex)) {
    flags |= WGPUBufferUsage_Vertex;
  }
  if (has_flag(usage, BufferUsage::Index)) {
    flags |= WGPUBufferUsage_Index;
  }
  if (has_flag(usage, BufferUsage::Uniform)) {
    flags |= WGPUBufferUsage_Uniform;
  }
  if (has_flag(usage, BufferUsage::Storage)) {
    flags |= WGPUBufferUsage_Storage;
  }
  if (has_flag(usage, BufferUsage::CopySrc)) {
    flags |= WGPUBufferUsage_CopySrc;
  }
  if (has_flag(usage, BufferUsage::CopyDst)) {
    flags |= WGPUBufferUsage_CopyDst;
  }
  if (has_flag(usage, BufferUsage::Indirect)) {
    flags |= WGPUBufferUsage_Indirect;
  }
  return flags;
}

WGPUTextureUsage texture_usage_to_wgpu(TextureUsage usage) {
  WGPUTextureUsage flags = WGPUTextureUsage_None;
  if (has_flag(usage, TextureUsage::Sampled)) {
    flags |= WGPUTextureUsage_TextureBinding;
  }
  if (has_flag(usage, TextureUsage::Storage)) {
    flags |= WGPUTextureUsage_StorageBinding;
  }
  if (has_flag(usage, TextureUsage::ColorTarget) || has_flag(usage, TextureUsage::DepthStencil)) {
    flags |= WGPUTextureUsage_RenderAttachment;
  }
  if (has_flag(usage, TextureUsage::CopySrc)) {
    flags |= WGPUTextureUsage_CopySrc;
  }
  if (has_flag(usage, TextureUsage::CopyDst)) {
    flags |= WGPUTextureUsage_CopyDst;
  }
  return flags;
}

WGPUShaderStage shader_stage_to_wgpu(ShaderStage stage) {
  WGPUShaderStage flags = WGPUShaderStage_None;
  if (has_flag(stage, ShaderStage::Vertex)) {
    flags |= WGPUShaderStage_Vertex;
  }
  if (has_flag(stage, ShaderStage::Fragment)) {
    flags |= WGPUShaderStage_Fragment;
  }
  if (has_flag(stage, ShaderStage::Compute)) {
    flags |= WGPUShaderStage_Compute;
  }
  return flags;
}

WGPUTextureDimension texture_dim_to_wgpu(TextureDimension dim) {
  return dim == TextureDimension::D3 ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
}

WGPUTextureViewDimension texture_view_dim_to_wgpu(TextureDimension dim) {
  switch (dim) {
  case TextureDimension::D2:
    return WGPUTextureViewDimension_2D;
  case TextureDimension::D2Array:
    return WGPUTextureViewDimension_2DArray;
  case TextureDimension::Cube:
    return WGPUTextureViewDimension_Cube;
  case TextureDimension::D3:
    return WGPUTextureViewDimension_3D;
  }
  return WGPUTextureViewDimension_2D;
}

WGPUTextureSampleType sample_type_to_wgpu(TextureSampleType type) {
  switch (type) {
  case TextureSampleType::Float:
    return WGPUTextureSampleType_Float;
  case TextureSampleType::UnfilterableFloat:
    return WGPUTextureSampleType_UnfilterableFloat;
  case TextureSampleType::Depth:
    return WGPUTextureSampleType_Depth;
  case TextureSampleType::Sint:
    return WGPUTextureSampleType_Sint;
  case TextureSampleType::Uint:
    return WGPUTextureSampleType_Uint;
  }
  return WGPUTextureSampleType_Float;
}

WGPUSamplerBindingType sampler_type_to_wgpu(SamplerBindingType type) {
  switch (type) {
  case SamplerBindingType::Filtering:
    return WGPUSamplerBindingType_Filtering;
  case SamplerBindingType::NonFiltering:
    return WGPUSamplerBindingType_NonFiltering;
  case SamplerBindingType::Comparison:
    return WGPUSamplerBindingType_Comparison;
  }
  return WGPUSamplerBindingType_Filtering;
}

WGPUStorageTextureAccess storage_access_to_wgpu(StorageAccess access) {
  switch (access) {
  case StorageAccess::WriteOnly:
    return WGPUStorageTextureAccess_WriteOnly;
  case StorageAccess::ReadOnly:
    return WGPUStorageTextureAccess_ReadOnly;
  case StorageAccess::ReadWrite:
    return WGPUStorageTextureAccess_ReadWrite;
  }
  return WGPUStorageTextureAccess_WriteOnly;
}

WGPUFilterMode filter_to_wgpu(Filter filter) {
  return filter == Filter::Nearest ? WGPUFilterMode_Nearest : WGPUFilterMode_Linear;
}

WGPUMipmapFilterMode mipmap_mode_to_wgpu(MipmapMode mode) {
  return mode == MipmapMode::Linear ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
}

WGPUAddressMode address_mode_to_wgpu(AddressMode mode) {
  switch (mode) {
  case AddressMode::ClampToEdge:
    return WGPUAddressMode_ClampToEdge;
  case AddressMode::Repeat:
    return WGPUAddressMode_Repeat;
  case AddressMode::MirrorRepeat:
    return WGPUAddressMode_MirrorRepeat;
  }
  return WGPUAddressMode_ClampToEdge;
}

WGPUCompareFunction compare_op_to_wgpu(CompareOp op) {
  switch (op) {
  case CompareOp::Never:
    return WGPUCompareFunction_Never;
  case CompareOp::Less:
    return WGPUCompareFunction_Less;
  case CompareOp::Equal:
    return WGPUCompareFunction_Equal;
  case CompareOp::LessEqual:
    return WGPUCompareFunction_LessEqual;
  case CompareOp::Greater:
    return WGPUCompareFunction_Greater;
  case CompareOp::NotEqual:
    return WGPUCompareFunction_NotEqual;
  case CompareOp::GreaterEqual:
    return WGPUCompareFunction_GreaterEqual;
  case CompareOp::Always:
    return WGPUCompareFunction_Always;
  }
  return WGPUCompareFunction_Less;
}

WGPULoadOp load_op_to_wgpu(LoadOp op) {
  return op == LoadOp::Load ? WGPULoadOp_Load : WGPULoadOp_Clear;
}

WGPUStoreOp store_op_to_wgpu(StoreOp op) {
  return op == StoreOp::Store ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
}

WGPUPrimitiveTopology topology_to_wgpu(Topology topology) {
  switch (topology) {
  case Topology::TriangleList:
    return WGPUPrimitiveTopology_TriangleList;
  case Topology::TriangleStrip:
    return WGPUPrimitiveTopology_TriangleStrip;
  case Topology::LineList:
    return WGPUPrimitiveTopology_LineList;
  case Topology::PointList:
    return WGPUPrimitiveTopology_PointList;
  }
  return WGPUPrimitiveTopology_TriangleList;
}

WGPUCullMode cull_mode_to_wgpu(CullMode cull) {
  switch (cull) {
  case CullMode::None:
    return WGPUCullMode_None;
  case CullMode::Front:
    return WGPUCullMode_Front;
  case CullMode::Back:
    return WGPUCullMode_Back;
  }
  return WGPUCullMode_Back;
}

WGPUFrontFace front_face_to_wgpu(FrontFace face) {
  return face == FrontFace::CW ? WGPUFrontFace_CW : WGPUFrontFace_CCW;
}

WGPUVertexFormat vertex_format_to_wgpu(VertexFormat format) {
  switch (format) {
  case VertexFormat::Float32:
    return WGPUVertexFormat_Float32;
  case VertexFormat::Float32x2:
    return WGPUVertexFormat_Float32x2;
  case VertexFormat::Float32x3:
    return WGPUVertexFormat_Float32x3;
  case VertexFormat::Float32x4:
    return WGPUVertexFormat_Float32x4;
  case VertexFormat::Uint32:
    return WGPUVertexFormat_Uint32;
  case VertexFormat::Uint32x2:
    return WGPUVertexFormat_Uint32x2;
  case VertexFormat::Uint32x4:
    return WGPUVertexFormat_Uint32x4;
  case VertexFormat::Unorm8x4:
    return WGPUVertexFormat_Unorm8x4;
  }
  return WGPUVertexFormat_Float32;
}

WGPUBlendFactor blend_factor_to_wgpu(BlendFactor factor) {
  switch (factor) {
  case BlendFactor::Zero:
    return WGPUBlendFactor_Zero;
  case BlendFactor::One:
    return WGPUBlendFactor_One;
  case BlendFactor::SrcColor:
    return WGPUBlendFactor_Src;
  case BlendFactor::OneMinusSrcColor:
    return WGPUBlendFactor_OneMinusSrc;
  case BlendFactor::SrcAlpha:
    return WGPUBlendFactor_SrcAlpha;
  case BlendFactor::OneMinusSrcAlpha:
    return WGPUBlendFactor_OneMinusSrcAlpha;
  case BlendFactor::DstColor:
    return WGPUBlendFactor_Dst;
  case BlendFactor::OneMinusDstColor:
    return WGPUBlendFactor_OneMinusDst;
  case BlendFactor::DstAlpha:
    return WGPUBlendFactor_DstAlpha;
  case BlendFactor::OneMinusDstAlpha:
    return WGPUBlendFactor_OneMinusDstAlpha;
  }
  return WGPUBlendFactor_One;
}

WGPUBlendOperation blend_op_to_wgpu(BlendOp op) {
  switch (op) {
  case BlendOp::Add:
    return WGPUBlendOperation_Add;
  case BlendOp::Subtract:
    return WGPUBlendOperation_Subtract;
  case BlendOp::ReverseSubtract:
    return WGPUBlendOperation_ReverseSubtract;
  case BlendOp::Min:
    return WGPUBlendOperation_Min;
  case BlendOp::Max:
    return WGPUBlendOperation_Max;
  }
  return WGPUBlendOperation_Add;
}

} // namespace rhi::webgpu
