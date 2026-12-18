#include "vk_translate.h"

#include "vk_common.h"

#include <limits>

namespace rhi::vulkan {

Error map_vk_result(VulkanContext& context, VkResult result) {
  if (result == VK_ERROR_DEVICE_LOST) {
    context.mark_device_lost();
  }
  return vk_result_to_error(result);
}

VkDeviceSize align_up(VkDeviceSize value, VkDeviceSize alignment) {
  if (alignment <= 1) {
    return value;
  }
  if (value > std::numeric_limits<VkDeviceSize>::max() - (alignment - 1)) {
    return 0;
  }
  return (value + alignment - 1) & ~(alignment - 1);
}

VkFormat rhi_format_to_vk(Format format) {
  switch (format) {
  case Format::RGBA8_UNORM:
    return VK_FORMAT_R8G8B8A8_UNORM;
  case Format::RGBA8_SRGB:
    return VK_FORMAT_R8G8B8A8_SRGB;
  case Format::BGRA8_UNORM:
    return VK_FORMAT_B8G8R8A8_UNORM;
  case Format::BGRA8_SRGB:
    return VK_FORMAT_B8G8R8A8_SRGB;
  case Format::RGBA16F:
    return VK_FORMAT_R16G16B16A16_SFLOAT;
  case Format::R32F:
    return VK_FORMAT_R32_SFLOAT;
  case Format::D32F:
    return VK_FORMAT_D32_SFLOAT;
  case Format::D24_S8:
    return VK_FORMAT_D24_UNORM_S8_UINT;
  case Format::BC7_SRGB:
    return VK_FORMAT_BC7_SRGB_BLOCK;
  case Format::Undefined:
    return VK_FORMAT_UNDEFINED;
  }
  return VK_FORMAT_UNDEFINED;
}

bool is_depth_format(Format format) {
  return format == Format::D32F || format == Format::D24_S8;
}

bool has_stencil_format(Format format) {
  return format == Format::D24_S8;
}

VkImageAspectFlags aspect_mask_for(Format format) {
  if (format == Format::D32F) {
    return VK_IMAGE_ASPECT_DEPTH_BIT;
  }
  if (format == Format::D24_S8) {
    return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
  }
  return VK_IMAGE_ASPECT_COLOR_BIT;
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

VkShaderStageFlags shader_stage_to_vk(ShaderStage stage) {
  VkShaderStageFlags flags = 0;
  if (has_flag(stage, ShaderStage::Vertex)) {
    flags |= VK_SHADER_STAGE_VERTEX_BIT;
  }
  if (has_flag(stage, ShaderStage::Fragment)) {
    flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
  }
  if (has_flag(stage, ShaderStage::Compute)) {
    flags |= VK_SHADER_STAGE_COMPUTE_BIT;
  }
  return flags;
}

VkDescriptorType binding_type_to_vk(BindingType type) {
  switch (type) {
  case BindingType::UniformBuffer:
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  case BindingType::UniformBufferDynamic:
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
  case BindingType::StorageBuffer:
  case BindingType::StorageBufferReadOnly:
    return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  case BindingType::SampledTexture:
    return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  case BindingType::Sampler:
    return VK_DESCRIPTOR_TYPE_SAMPLER;
  case BindingType::StorageTexture:
    return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  }
  return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

VkFilter filter_to_vk(Filter filter) {
  return filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerMipmapMode mipmap_mode_to_vk(MipmapMode mode) {
  return mode == MipmapMode::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
}

VkSamplerAddressMode address_mode_to_vk(AddressMode mode) {
  switch (mode) {
  case AddressMode::ClampToEdge:
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  case AddressMode::Repeat:
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  case AddressMode::MirrorRepeat:
    return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
  }
  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
}

VkCompareOp compare_op_to_vk(CompareOp op) {
  switch (op) {
  case CompareOp::Never:
    return VK_COMPARE_OP_NEVER;
  case CompareOp::Less:
    return VK_COMPARE_OP_LESS;
  case CompareOp::Equal:
    return VK_COMPARE_OP_EQUAL;
  case CompareOp::LessEqual:
    return VK_COMPARE_OP_LESS_OR_EQUAL;
  case CompareOp::Greater:
    return VK_COMPARE_OP_GREATER;
  case CompareOp::NotEqual:
    return VK_COMPARE_OP_NOT_EQUAL;
  case CompareOp::GreaterEqual:
    return VK_COMPARE_OP_GREATER_OR_EQUAL;
  case CompareOp::Always:
    return VK_COMPARE_OP_ALWAYS;
  }
  return VK_COMPARE_OP_LESS;
}

VkAttachmentLoadOp load_op_to_vk(LoadOp op) {
  switch (op) {
  case LoadOp::Load:
    return VK_ATTACHMENT_LOAD_OP_LOAD;
  case LoadOp::Clear:
    return VK_ATTACHMENT_LOAD_OP_CLEAR;
  case LoadOp::DontCare:
    return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  }
  return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}

VkAttachmentStoreOp store_op_to_vk(StoreOp op) {
  return op == StoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

VkPrimitiveTopology topology_to_vk(Topology topology) {
  switch (topology) {
  case Topology::TriangleList:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  case Topology::TriangleStrip:
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  case Topology::LineList:
    return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
  case Topology::PointList:
    return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
  }
  return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

VkCullModeFlags cull_mode_to_vk(CullMode cull) {
  switch (cull) {
  case CullMode::None:
    return VK_CULL_MODE_NONE;
  case CullMode::Front:
    return VK_CULL_MODE_FRONT_BIT;
  case CullMode::Back:
    return VK_CULL_MODE_BACK_BIT;
  }
  return VK_CULL_MODE_BACK_BIT;
}

VkFrontFace front_face_to_vk(FrontFace face) {
  return face == FrontFace::CW ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
}

VkFormat vertex_format_to_vk(VertexFormat format) {
  switch (format) {
  case VertexFormat::Float32:
    return VK_FORMAT_R32_SFLOAT;
  case VertexFormat::Float32x2:
    return VK_FORMAT_R32G32_SFLOAT;
  case VertexFormat::Float32x3:
    return VK_FORMAT_R32G32B32_SFLOAT;
  case VertexFormat::Float32x4:
    return VK_FORMAT_R32G32B32A32_SFLOAT;
  case VertexFormat::Uint32:
    return VK_FORMAT_R32_UINT;
  case VertexFormat::Uint32x2:
    return VK_FORMAT_R32G32_UINT;
  case VertexFormat::Uint32x4:
    return VK_FORMAT_R32G32B32A32_UINT;
  case VertexFormat::Unorm8x4:
    return VK_FORMAT_R8G8B8A8_UNORM;
  }
  return VK_FORMAT_UNDEFINED;
}

VkBlendFactor blend_factor_to_vk(BlendFactor factor) {
  switch (factor) {
  case BlendFactor::Zero:
    return VK_BLEND_FACTOR_ZERO;
  case BlendFactor::One:
    return VK_BLEND_FACTOR_ONE;
  case BlendFactor::SrcColor:
    return VK_BLEND_FACTOR_SRC_COLOR;
  case BlendFactor::OneMinusSrcColor:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
  case BlendFactor::SrcAlpha:
    return VK_BLEND_FACTOR_SRC_ALPHA;
  case BlendFactor::OneMinusSrcAlpha:
    return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  case BlendFactor::DstColor:
    return VK_BLEND_FACTOR_DST_COLOR;
  case BlendFactor::OneMinusDstColor:
    return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
  case BlendFactor::DstAlpha:
    return VK_BLEND_FACTOR_DST_ALPHA;
  case BlendFactor::OneMinusDstAlpha:
    return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
  }
  return VK_BLEND_FACTOR_ONE;
}

VkBlendOp blend_op_to_vk(BlendOp op) {
  switch (op) {
  case BlendOp::Add:
    return VK_BLEND_OP_ADD;
  case BlendOp::Subtract:
    return VK_BLEND_OP_SUBTRACT;
  case BlendOp::ReverseSubtract:
    return VK_BLEND_OP_REVERSE_SUBTRACT;
  case BlendOp::Min:
    return VK_BLEND_OP_MIN;
  case BlendOp::Max:
    return VK_BLEND_OP_MAX;
  }
  return VK_BLEND_OP_ADD;
}

void transition_image(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, uint32_t base_mip,
  uint32_t mip_count, uint32_t base_layer, uint32_t layer_count, VkImageLayout old_layout, VkImageLayout new_layout,
  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
  VkAccessFlags2 dst_access) {
  if (old_layout == new_layout && src_access == 0) {
    return;
  }
  VkImageMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
    .pNext = nullptr,
    .srcStageMask = src_stage,
    .srcAccessMask = src_access,
    .dstStageMask = dst_stage,
    .dstAccessMask = dst_access,
    .oldLayout = old_layout,
    .newLayout = new_layout,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .image = image,
    .subresourceRange{
      .aspectMask = aspect,
      .baseMipLevel = base_mip,
      .levelCount = mip_count,
      .baseArrayLayer = base_layer,
      .layerCount = layer_count,
    },
  };
  VkDependencyInfo dep{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = 0,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers = nullptr,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(cmd, &dep);
}

void stage_access_for_layout(VkImageLayout layout, VkPipelineStageFlags2& stage, VkAccessFlags2& access) {
  switch (layout) {
  case VK_IMAGE_LAYOUT_UNDEFINED:
    stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    access = 0;
    break;
  case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
    stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
    break;
  case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
    stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    break;
  case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
    stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    access = VK_ACCESS_2_TRANSFER_READ_BIT;
    break;
  case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
    stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    access = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    break;
  case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
    stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    access = VK_ACCESS_2_SHADER_READ_BIT;
    break;
  case VK_IMAGE_LAYOUT_GENERAL:
    stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    break;
  case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
    stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    access = 0;
    break;
  default:
    stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    break;
  }
}

void emit_buffer_barrier(VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
  VkAccessFlags2 dst_access) {
  VkBufferMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
    .pNext = nullptr,
    .srcStageMask = src_stage,
    .srcAccessMask = src_access,
    .dstStageMask = dst_stage,
    .dstAccessMask = dst_access,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .buffer = buffer,
    .offset = offset,
    .size = size,
  };
  VkDependencyInfo dep{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = 0,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 1,
    .pBufferMemoryBarriers = &barrier,
    .imageMemoryBarrierCount = 0,
    .pImageMemoryBarriers = nullptr,
  };
  vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace rhi::vulkan
