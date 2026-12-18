#pragma once

#include "rhi/rhi.h"
#include "vk_context.h"

#include <cstdint>

namespace rhi::vulkan {

Error map_vk_result(VulkanContext& context, VkResult result);
VkDeviceSize align_up(VkDeviceSize value, VkDeviceSize alignment);

VkFormat rhi_format_to_vk(Format format);
bool is_depth_format(Format format);
bool has_stencil_format(Format format);
VkImageAspectFlags aspect_mask_for(Format format);
uint32_t bytes_per_pixel(Format format);

VkShaderStageFlags shader_stage_to_vk(ShaderStage stage);
VkDescriptorType binding_type_to_vk(BindingType type);
VkFilter filter_to_vk(Filter filter);
VkSamplerMipmapMode mipmap_mode_to_vk(MipmapMode mode);
VkSamplerAddressMode address_mode_to_vk(AddressMode mode);
VkCompareOp compare_op_to_vk(CompareOp op);
VkAttachmentLoadOp load_op_to_vk(LoadOp op);
VkAttachmentStoreOp store_op_to_vk(StoreOp op);
VkPrimitiveTopology topology_to_vk(Topology topology);
VkCullModeFlags cull_mode_to_vk(CullMode cull);
VkFrontFace front_face_to_vk(FrontFace face);
VkFormat vertex_format_to_vk(VertexFormat format);
VkBlendFactor blend_factor_to_vk(BlendFactor factor);
VkBlendOp blend_op_to_vk(BlendOp op);

void transition_image(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, uint32_t base_mip,
  uint32_t mip_count, uint32_t base_layer, uint32_t layer_count, VkImageLayout old_layout, VkImageLayout new_layout,
  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
  VkAccessFlags2 dst_access);
void stage_access_for_layout(VkImageLayout layout, VkPipelineStageFlags2& stage, VkAccessFlags2& access);
void emit_buffer_barrier(VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
  VkAccessFlags2 dst_access);

} // namespace rhi::vulkan
