#pragma once

#include "rhi/rhi.h"

#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace rhi::webgpu {

template <typename E> constexpr bool has_flag(E value, E flag) {
  return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
}

uint64_t align_up_u64(uint64_t value, uint64_t alignment);
uint32_t align_up_u32(uint32_t value, uint32_t alignment);
WGPUStringView to_wgpu_string(const char* text);
bool is_spirv_binary(std::span<const std::byte> code);

WGPUTextureFormat rhi_format_to_wgpu(Format format);
Format wgpu_format_to_rhi(WGPUTextureFormat format);
uint32_t bytes_per_pixel(Format format);

WGPUBufferUsage buffer_usage_to_wgpu(BufferUsage usage);
WGPUTextureUsage texture_usage_to_wgpu(TextureUsage usage);
WGPUShaderStage shader_stage_to_wgpu(ShaderStage stage);
WGPUTextureDimension texture_dim_to_wgpu(TextureDimension dim);
WGPUTextureViewDimension texture_view_dim_to_wgpu(TextureDimension dim);
WGPUTextureSampleType sample_type_to_wgpu(TextureSampleType type);
WGPUSamplerBindingType sampler_type_to_wgpu(SamplerBindingType type);
WGPUStorageTextureAccess storage_access_to_wgpu(StorageAccess access);
WGPUFilterMode filter_to_wgpu(Filter filter);
WGPUMipmapFilterMode mipmap_mode_to_wgpu(MipmapMode mode);
WGPUAddressMode address_mode_to_wgpu(AddressMode mode);
WGPUCompareFunction compare_op_to_wgpu(CompareOp op);
WGPULoadOp load_op_to_wgpu(LoadOp op);
WGPUStoreOp store_op_to_wgpu(StoreOp op);
WGPUPrimitiveTopology topology_to_wgpu(Topology topology);
WGPUCullMode cull_mode_to_wgpu(CullMode cull);
WGPUFrontFace front_face_to_wgpu(FrontFace face);
WGPUVertexFormat vertex_format_to_wgpu(VertexFormat format);
WGPUBlendFactor blend_factor_to_wgpu(BlendFactor factor);
WGPUBlendOperation blend_op_to_wgpu(BlendOp op);

} // namespace rhi::webgpu
