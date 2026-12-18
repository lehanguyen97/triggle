#include "vk_device_impl.h"

#include "vk_translate.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace rhi::vulkan {

bool VulkanDevice::Impl::resolve_texture(Texture handle, ResolvedTexture& out) {
  out = {};
  if (!handle) {
    return false;
  }
  if ((handle.raw & SWAPCHAIN_TEXTURE_BIT) != 0) {
    if (active_slot_ == nullptr) {
      return false;
    }
    for (AcquiredSwapchain& acq : active_slot_->acquired_swapchains) {
      if (acq.texture_handle == handle) {
        out.image = acq.image;
        out.view = acq.view;
        out.format = acq.format;
        out.width = acq.extent.width;
        out.height = acq.extent.height;
        out.depth_or_layers = 1;
        out.mip_levels = 1;
        out.usage = TextureUsage::ColorTarget | (acq.supports_transfer_src ? TextureUsage::CopySrc : TextureUsage::None);
        out.current_layout = &acq.current_layout;
        out.is_swapchain = true;
        out.supports_transfer_src = acq.supports_transfer_src;
        return true;
      }
    }
    return false;
  }
  TextureData* tex = textures_.get(handle);
  if (tex == nullptr) {
    return false;
  }
  out.image = tex->image;
  out.view = tex->view;
  out.format = tex->format;
  out.width = tex->width;
  out.height = tex->height;
  out.depth_or_layers = tex->depth_or_layers;
  out.mip_levels = tex->mip_levels;
  out.usage = tex->usage;
  out.current_layout = &tex->current_layout;
  out.is_swapchain = false;
  out.supports_transfer_src = has_flag(tex->usage, TextureUsage::CopySrc);
  return true;
}

SwapchainImage VulkanDevice::Impl::VulkanCommandBuffer::acquire_swapchain(Surface surface) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::None || slot->sticky_error != Error::Ok) {
    return {};
  }
  SurfaceData* surf = impl_.surfaces_.get(surface);
  if (surf == nullptr || !surf->swapchain) {
    slot->sticky_error = Error::BadHandle;
    return {};
  }
  for (const AcquiredSwapchain& existing : slot->acquired_swapchains) {
    if (existing.surface_handle == surface) {
      slot->sticky_error = Error::BadState;
      return {};
    }
  }
  // Each command slot owns one acquire semaphore, limiting acquisition to one swapchain per command buffer.
  if (!slot->acquired_swapchains.empty()) {
    slot->sticky_error = Error::Unsupported;
    return {};
  }
  if (!impl_.recreate_acquire_semaphore(*slot)) {
    slot->sticky_error = Error::BadState;
    return {};
  }

  const SwapchainAcquireResult acq_res = surf->swapchain->acquire(slot->acquire_semaphore);
  if (acq_res == SwapchainAcquireResult::OutOfDate || acq_res == SwapchainAcquireResult::Suspended) {
    return {};
  }
  if (acq_res == SwapchainAcquireResult::Fatal) {
    slot->sticky_error = impl_.context_.is_lost() ? Error::DeviceLost : Error::BadState;
    return {};
  }

  impl_.swapchain_generation_ = impl_.swapchain_generation_ == std::numeric_limits<uint16_t>::max()
    ? 1
    : static_cast<uint16_t>(impl_.swapchain_generation_ + 1);
  const uint32_t acq_index = static_cast<uint32_t>(slot->acquired_swapchains.size());
  const Texture tex_handle{
    (static_cast<uint32_t>(impl_.swapchain_generation_) << 16u) | SWAPCHAIN_TEXTURE_BIT | acq_index,
  };

  AcquiredSwapchain acq{};
  acq.surface_handle = surface;
  acq.texture_handle = tex_handle;
  acq.image_index = surf->swapchain->current_image_index();
  acq.image = surf->swapchain->current_image();
  acq.view = surf->swapchain->current_image_view();
  acq.render_complete = surf->swapchain->current_render_complete_semaphore();
  acq.extent = surf->swapchain->extent();
  acq.format = surf->swapchain->rhi_format();
  acq.current_layout = VK_IMAGE_LAYOUT_UNDEFINED;
  acq.supports_transfer_src = surf->swapchain->supports_transfer_src();
  slot->acquired_swapchains.push_back(acq);

  return SwapchainImage{
    .texture = tex_handle,
    .width = acq.extent.width,
    .height = acq.extent.height,
    .format = acq.format,
  };
}

CopyPass* VulkanDevice::Impl::VulkanCommandBuffer::begin_copy_pass() {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::None || slot->sticky_error != Error::Ok) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return nullptr;
  }
  slot->active_pass = PassKind::Copy;
  return &impl_.copy_pass_;
}

RenderPass* VulkanDevice::Impl::VulkanCommandBuffer::begin_render_pass(const RenderPassDesc& desc) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::None || slot->sticky_error != Error::Ok) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return nullptr;
  }
  if (desc.color_attachments.empty() && !desc.depth_attachment.texture) {
    slot->sticky_error = Error::BadState;
    return nullptr;
  }

  std::vector<VkRenderingAttachmentInfo> color_infos;
  color_infos.reserve(desc.color_attachments.size());
  slot->active_render_color_textures.clear();
  slot->active_render_depth_texture = {};

  uint32_t render_width = 0;
  uint32_t render_height = 0;

  for (const ColorAttachment& att : desc.color_attachments) {
    ResolvedTexture tex{};
    if (!impl_.resolve_texture(att.texture, tex) || !has_flag(tex.usage, TextureUsage::ColorTarget) ||
      is_depth_format(tex.format)) {
      slot->sticky_error = Error::BadHandle;
      return nullptr;
    }
    if (render_width == 0) {
      render_width = tex.width;
      render_height = tex.height;
    } else if (render_width != tex.width || render_height != tex.height) {
      slot->sticky_error = Error::BadState;
      return nullptr;
    }

    VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    VkAccessFlags2 src_access = 0;
    const VkImageLayout old_layout = *tex.current_layout;
    if (tex.is_swapchain && old_layout == VK_IMAGE_LAYOUT_UNDEFINED) {
      src_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
      src_access = 0;
    } else {
      stage_access_for_layout(old_layout, src_stage, src_access);
    }
    transition_image(slot->buffer, tex.image, VK_IMAGE_ASPECT_COLOR_BIT, 0, tex.mip_levels, 0, tex.depth_or_layers,
      old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, src_stage, src_access,
      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    *tex.current_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkRenderingAttachmentInfo info{
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .pNext = nullptr,
      .imageView = tex.view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .resolveMode = VK_RESOLVE_MODE_NONE,
      .resolveImageView = VK_NULL_HANDLE,
      .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .loadOp = load_op_to_vk(att.load_op),
      .storeOp = store_op_to_vk(att.store_op),
      .clearValue{.color{{att.clear_color[0], att.clear_color[1], att.clear_color[2], att.clear_color[3]}}},
    };
    color_infos.push_back(info);
    if (!tex.is_swapchain) {
      slot->active_render_color_textures.push_back(att.texture);
    }
  }

  VkRenderingAttachmentInfo depth_info{};
  VkRenderingAttachmentInfo stencil_info{};
  bool has_depth = false;
  bool has_stencil = false;
  if (desc.depth_attachment.texture) {
    ResolvedTexture dtex{};
    if (!impl_.resolve_texture(desc.depth_attachment.texture, dtex) ||
      !has_flag(dtex.usage, TextureUsage::DepthStencil) || !is_depth_format(dtex.format)) {
      slot->sticky_error = Error::BadHandle;
      return nullptr;
    }
    if (render_width == 0) {
      render_width = dtex.width;
      render_height = dtex.height;
    } else if (render_width != dtex.width || render_height != dtex.height) {
      slot->sticky_error = Error::BadState;
      return nullptr;
    }

    VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    VkAccessFlags2 src_access = 0;
    stage_access_for_layout(*dtex.current_layout, src_stage, src_access);
    transition_image(slot->buffer, dtex.image, aspect_mask_for(dtex.format), 0, dtex.mip_levels, 0,
      dtex.depth_or_layers, *dtex.current_layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, src_stage,
      src_access, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    *dtex.current_layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    depth_info = VkRenderingAttachmentInfo{
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .pNext = nullptr,
      .imageView = dtex.view,
      .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      .resolveMode = VK_RESOLVE_MODE_NONE,
      .resolveImageView = VK_NULL_HANDLE,
      .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .loadOp = load_op_to_vk(desc.depth_attachment.depth_load_op),
      .storeOp = store_op_to_vk(desc.depth_attachment.depth_store_op),
      .clearValue{.depthStencil{desc.depth_attachment.clear_depth, desc.depth_attachment.clear_stencil}},
    };
    has_depth = true;
    if (has_stencil_format(dtex.format)) {
      stencil_info = depth_info;
      stencil_info.loadOp = load_op_to_vk(desc.depth_attachment.stencil_load_op);
      stencil_info.storeOp = store_op_to_vk(desc.depth_attachment.stencil_store_op);
      has_stencil = true;
    }
    slot->active_render_depth_texture = desc.depth_attachment.texture;
  }

  const VkExtent2D extent{render_width, render_height};
  VkRenderingInfo rendering{
    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
    .pNext = nullptr,
    .flags = 0,
    .renderArea{.offset{0, 0}, .extent = extent},
    .layerCount = 1,
    .viewMask = 0,
    .colorAttachmentCount = static_cast<uint32_t>(color_infos.size()),
    .pColorAttachments = color_infos.empty() ? nullptr : color_infos.data(),
    .pDepthAttachment = has_depth ? &depth_info : nullptr,
    .pStencilAttachment = has_stencil ? &stencil_info : nullptr,
  };
  vkCmdBeginRendering(slot->buffer, &rendering);

  const VkViewport viewport{
    .x = 0.0f,
    .y = 0.0f,
    .width = static_cast<float>(extent.width),
    .height = static_cast<float>(extent.height),
    .minDepth = 0.0f,
    .maxDepth = 1.0f,
  };
  const VkRect2D scissor{.offset{0, 0}, .extent = extent};
  vkCmdSetViewport(slot->buffer, 0, 1, &viewport);
  vkCmdSetScissor(slot->buffer, 0, 1, &scissor);

  slot->active_pass = PassKind::Render;
  slot->bound_graphics_pipeline = {};
  slot->index_buffer_bound = false;
  return &impl_.render_pass_;
}

ComputePass* VulkanDevice::Impl::VulkanCommandBuffer::begin_compute_pass() {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::None || slot->sticky_error != Error::Ok) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return nullptr;
  }
  slot->active_pass = PassKind::Compute;
  slot->bound_compute_pipeline = {};
  slot->compute_dispatched = false;
  return &impl_.compute_pass_;
}

void VulkanDevice::Impl::VulkanCopyPass::upload_buffer(Buffer dst, uint64_t dst_offset,
  std::span<const std::byte> data) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy || slot->sticky_error != Error::Ok) {
    return;
  }
  BufferData* dst_buf = impl_.buffers_.get(dst);
  if (dst_buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (!has_flag(dst_buf->usage, BufferUsage::CopyDst) || dst_offset > dst_buf->size ||
    data.size() > dst_buf->size - dst_offset) {
    slot->sticky_error = Error::BadState;
    return;
  }
  if (data.empty()) {
    return;
  }

  VkBuffer staging_buf = VK_NULL_HANDLE;
  VmaAllocation staging_alloc = VK_NULL_HANDLE;
  void* mapped = nullptr;
  bool coherent = false;
  if (!impl_.create_staging_buffer(data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false, staging_buf, staging_alloc,
        mapped, coherent)) {
    slot->sticky_error = Error::OutOfMemory;
    return;
  }
  std::memcpy(mapped, data.data(), data.size());
  if (!coherent) {
    (void)vmaFlushAllocation(impl_.context_.allocator, staging_alloc, 0, VK_WHOLE_SIZE);
  }
  slot->stagings.push_back({staging_buf, staging_alloc});

  emit_buffer_barrier(slot->buffer, dst_buf->buffer, dst_offset, data.size(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT);
  const VkBufferCopy copy{
    .srcOffset = 0,
    .dstOffset = dst_offset,
    .size = data.size(),
  };
  vkCmdCopyBuffer(slot->buffer, staging_buf, dst_buf->buffer, 1, &copy);
  emit_buffer_barrier(slot->buffer, dst_buf->buffer, dst_offset, data.size(), VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
}

void VulkanDevice::Impl::VulkanCopyPass::upload_texture(Texture dst, const TextureRegion& region,
  std::span<const std::byte> data, uint32_t src_row_pitch) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy || slot->sticky_error != Error::Ok) {
    return;
  }
  ResolvedTexture tex{};
  if (!impl_.resolve_texture(dst, tex) || tex.is_swapchain) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  const uint32_t bpp = bytes_per_pixel(tex.format);
  if (!has_flag(tex.usage, TextureUsage::CopyDst) || bpp == 0 || region.width == 0 || region.height == 0 ||
    region.depth == 0 || region.mip_level >= tex.mip_levels) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const uint32_t tight_row = region.width * bpp;
  const uint32_t row_pitch = src_row_pitch == 0 ? tight_row : src_row_pitch;
  if (row_pitch < tight_row) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const uint64_t tight_total = static_cast<uint64_t>(tight_row) * region.height * region.depth;
  const uint64_t src_required =
    static_cast<uint64_t>(row_pitch) * (static_cast<uint64_t>(region.height) * region.depth - 1) + tight_row;
  if (data.size() < src_required) {
    slot->sticky_error = Error::BadState;
    return;
  }

  VkBuffer staging_buf = VK_NULL_HANDLE;
  VmaAllocation staging_alloc = VK_NULL_HANDLE;
  void* mapped = nullptr;
  bool coherent = false;
  if (!impl_.create_staging_buffer(tight_total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false, staging_buf, staging_alloc,
        mapped, coherent)) {
    slot->sticky_error = Error::OutOfMemory;
    return;
  }
  auto* dst_bytes = static_cast<std::byte*>(mapped);
  if (row_pitch == tight_row) {
    std::memcpy(dst_bytes, data.data(), tight_total);
  } else {
    const uint64_t total_rows = static_cast<uint64_t>(region.height) * region.depth;
    for (uint64_t row = 0; row < total_rows; ++row) {
      std::memcpy(dst_bytes + row * tight_row, data.data() + row * row_pitch, tight_row);
    }
  }
  if (!coherent) {
    (void)vmaFlushAllocation(impl_.context_.allocator, staging_alloc, 0, VK_WHOLE_SIZE);
  }
  slot->stagings.push_back({staging_buf, staging_alloc});

  const VkImageAspectFlags aspect = aspect_mask_for(tex.format);
  VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
  VkAccessFlags2 src_access = 0;
  stage_access_for_layout(*tex.current_layout, src_stage, src_access);
  transition_image(slot->buffer, tex.image, aspect, 0, tex.mip_levels, 0, tex.depth_or_layers, *tex.current_layout,
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, src_stage, src_access, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT);

  const VkBufferImageCopy copy{
    .bufferOffset = 0,
    .bufferRowLength = 0,
    .bufferImageHeight = 0,
    .imageSubresource{
      .aspectMask = aspect,
      .mipLevel = region.mip_level,
      .baseArrayLayer = region.array_layer,
      .layerCount = 1,
    },
    .imageOffset{static_cast<int32_t>(region.x), static_cast<int32_t>(region.y), static_cast<int32_t>(region.z)},
    .imageExtent{region.width, region.height, region.depth},
  };
  vkCmdCopyBufferToImage(slot->buffer, staging_buf, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

  VkImageLayout post_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  VkPipelineStageFlags2 post_stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkAccessFlags2 post_access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  if (has_flag(tex.usage, TextureUsage::Sampled)) {
    post_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    post_stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    post_access = VK_ACCESS_2_SHADER_READ_BIT;
  } else if (has_flag(tex.usage, TextureUsage::Storage)) {
    post_layout = VK_IMAGE_LAYOUT_GENERAL;
  }
  if (post_layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
    transition_image(slot->buffer, tex.image, aspect, 0, tex.mip_levels, 0, tex.depth_or_layers,
      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, post_layout, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      VK_ACCESS_2_TRANSFER_WRITE_BIT, post_stage, post_access);
  }
  *tex.current_layout = post_layout;
}

void VulkanDevice::Impl::VulkanCopyPass::copy_buffer(Buffer src, uint64_t src_offset, Buffer dst, uint64_t dst_offset,
  uint64_t size) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy || slot->sticky_error != Error::Ok) {
    return;
  }
  BufferData* src_buf = impl_.buffers_.get(src);
  BufferData* dst_buf = impl_.buffers_.get(dst);
  if (src_buf == nullptr || dst_buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (!has_flag(src_buf->usage, BufferUsage::CopySrc) || !has_flag(dst_buf->usage, BufferUsage::CopyDst) ||
    src_offset > src_buf->size || size > src_buf->size - src_offset || dst_offset > dst_buf->size ||
    size > dst_buf->size - dst_offset) {
    slot->sticky_error = Error::BadState;
    return;
  }
  if (size == 0) {
    return;
  }
  emit_buffer_barrier(slot->buffer, src_buf->buffer, src_offset, size, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
  emit_buffer_barrier(slot->buffer, dst_buf->buffer, dst_offset, size, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT);
  const VkBufferCopy copy{
    .srcOffset = src_offset,
    .dstOffset = dst_offset,
    .size = size,
  };
  vkCmdCopyBuffer(slot->buffer, src_buf->buffer, dst_buf->buffer, 1, &copy);
  emit_buffer_barrier(slot->buffer, dst_buf->buffer, dst_offset, size, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
}

void VulkanDevice::Impl::VulkanCopyPass::copy_texture_to_buffer(Texture src, const TextureRegion& region, Buffer dst,
  uint64_t dst_offset, uint32_t dst_row_pitch) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy || slot->sticky_error != Error::Ok) {
    return;
  }
  ResolvedTexture tex{};
  BufferData* dst_buf = impl_.buffers_.get(dst);
  if (!impl_.resolve_texture(src, tex) || dst_buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  const uint32_t bpp = bytes_per_pixel(tex.format);
  if (!tex.supports_transfer_src || !has_flag(dst_buf->usage, BufferUsage::CopyDst) || bpp == 0 || region.width == 0 ||
    region.height == 0 || region.depth == 0 || region.mip_level >= tex.mip_levels) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const uint32_t tight_row = region.width * bpp;
  const uint32_t row_pitch = dst_row_pitch == 0 ? tight_row : dst_row_pitch;
  if (row_pitch < tight_row || row_pitch % bpp != 0) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const uint64_t total_bytes = static_cast<uint64_t>(row_pitch) * region.height * region.depth;
  if (dst_offset > dst_buf->size || total_bytes > dst_buf->size - dst_offset) {
    slot->sticky_error = Error::BadState;
    return;
  }

  const VkImageAspectFlags aspect = aspect_mask_for(tex.format);
  VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
  VkAccessFlags2 src_access = 0;
  stage_access_for_layout(*tex.current_layout, src_stage, src_access);
  transition_image(slot->buffer, tex.image, aspect, 0, tex.mip_levels, 0, tex.depth_or_layers, *tex.current_layout,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, src_stage, src_access, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_READ_BIT);
  *tex.current_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

  const VkBufferImageCopy copy{
    .bufferOffset = dst_offset,
    .bufferRowLength = row_pitch / bpp,
    .bufferImageHeight = region.height,
    .imageSubresource{
      .aspectMask = aspect,
      .mipLevel = region.mip_level,
      .baseArrayLayer = region.array_layer,
      .layerCount = 1,
    },
    .imageOffset{static_cast<int32_t>(region.x), static_cast<int32_t>(region.y), static_cast<int32_t>(region.z)},
    .imageExtent{region.width, region.height, region.depth},
  };
  vkCmdCopyImageToBuffer(slot->buffer, tex.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_buf->buffer, 1, &copy);

  emit_buffer_barrier(slot->buffer, dst_buf->buffer, dst_offset, total_bytes, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
}

Readback VulkanDevice::Impl::VulkanCopyPass::readback_buffer(Buffer src, uint64_t src_offset, uint64_t size) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy || slot->sticky_error != Error::Ok) {
    return {};
  }
  BufferData* src_buf = impl_.buffers_.get(src);
  if (src_buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return {};
  }
  if (!has_flag(src_buf->usage, BufferUsage::CopySrc) || size == 0 || src_offset > src_buf->size ||
    size > src_buf->size - src_offset) {
    slot->sticky_error = Error::BadState;
    return {};
  }

  ReadbackData rb{};
  rb.size = size;
  if (!impl_.create_staging_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, rb.buffer, rb.allocation, rb.mapped,
        rb.host_coherent)) {
    slot->sticky_error = Error::OutOfMemory;
    return {};
  }

  emit_buffer_barrier(slot->buffer, src_buf->buffer, src_offset, size, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
  const VkBufferCopy copy{
    .srcOffset = src_offset,
    .dstOffset = 0,
    .size = size,
  };
  vkCmdCopyBuffer(slot->buffer, src_buf->buffer, rb.buffer, 1, &copy);
  emit_buffer_barrier(slot->buffer, rb.buffer, 0, size, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);

  const Readback handle = impl_.readbacks_.allocate(std::move(rb));
  if (!handle) {
    vmaDestroyBuffer(impl_.context_.allocator, rb.buffer, rb.allocation);
    slot->sticky_error = Error::OutOfMemory;
    return {};
  }
  slot->pending_readbacks.push_back(handle);
  return handle;
}

void VulkanDevice::Impl::VulkanCopyPass::end() {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Copy) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return;
  }
  slot->active_pass = PassKind::None;
}

void VulkanDevice::Impl::VulkanRenderPass::bind_pipeline(GraphicsPipeline pipeline) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines_.get(pipeline);
  if (gp == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  slot->bound_graphics_pipeline = pipeline;
  vkCmdBindPipeline(slot->buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, gp->pipeline);
}

void VulkanDevice::Impl::VulkanRenderPass::bind_group(uint32_t set, BindGroup group,
  std::span<const uint32_t> dynamic_offsets) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines_.get(slot->bound_graphics_pipeline);
  BindGroupData* bg = impl_.bind_groups_.get(group);
  if (gp == nullptr || set >= gp->bind_group_count) {
    slot->sticky_error = Error::BadState;
    return;
  }
  if (bg == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (dynamic_offsets.size() != bg->dynamic_offset_count) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdBindDescriptorSets(slot->buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, gp->layout, set, 1, &bg->set,
    static_cast<uint32_t>(dynamic_offsets.size()), dynamic_offsets.empty() ? nullptr : dynamic_offsets.data());
}

void VulkanDevice::Impl::VulkanRenderPass::push_uniform(std::span<const std::byte> data) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines_.get(slot->bound_graphics_pipeline);
  if (gp == nullptr || gp->push_uniform_size == 0 || data.empty() || data.size() > gp->push_uniform_size) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdPushConstants(slot->buffer, gp->layout, gp->push_uniform_stages, 0, static_cast<uint32_t>(data.size()),
    data.data());
}

void VulkanDevice::Impl::VulkanRenderPass::bind_vertex_buffer(uint32_t slot_index, Buffer buffer, uint64_t offset) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  BufferData* buf = impl_.buffers_.get(buffer);
  if (buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (slot_index >= MAX_VERTEX_BUFFERS || !has_flag(buf->usage, BufferUsage::Vertex) || offset > buf->size) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const VkDeviceSize vk_offset = static_cast<VkDeviceSize>(offset);
  vkCmdBindVertexBuffers(slot->buffer, slot_index, 1, &buf->buffer, &vk_offset);
}

void VulkanDevice::Impl::VulkanRenderPass::bind_index_buffer(Buffer buffer, IndexType type, uint64_t offset) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  BufferData* buf = impl_.buffers_.get(buffer);
  if (buf == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (!has_flag(buf->usage, BufferUsage::Index) || offset > buf->size) {
    slot->sticky_error = Error::BadState;
    return;
  }
  const VkIndexType vk_type = type == IndexType::Uint32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
  vkCmdBindIndexBuffer(slot->buffer, buf->buffer, static_cast<VkDeviceSize>(offset), vk_type);
  slot->index_buffer_bound = true;
}

void VulkanDevice::Impl::VulkanRenderPass::set_viewport(float x, float y, float width, float height, float min_depth,
  float max_depth) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  const VkViewport vp{x, y, width, height, min_depth, max_depth};
  vkCmdSetViewport(slot->buffer, 0, 1, &vp);
}

void VulkanDevice::Impl::VulkanRenderPass::set_scissor(int32_t x, int32_t y, uint32_t width, uint32_t height) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  const VkRect2D rect{{x, y}, {width, height}};
  vkCmdSetScissor(slot->buffer, 0, 1, &rect);
}

void VulkanDevice::Impl::VulkanRenderPass::draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
  uint32_t first_instance) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  if (!slot->bound_graphics_pipeline || vertex_count == 0 || instance_count == 0) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdDraw(slot->buffer, vertex_count, instance_count, first_vertex, first_instance);
}

void VulkanDevice::Impl::VulkanRenderPass::draw_indexed(uint32_t index_count, uint32_t instance_count,
  uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render || slot->sticky_error != Error::Ok) {
    return;
  }
  if (!slot->bound_graphics_pipeline || !slot->index_buffer_bound || index_count == 0 || instance_count == 0) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdDrawIndexed(slot->buffer, index_count, instance_count, first_index, vertex_offset, first_instance);
}

void VulkanDevice::Impl::VulkanRenderPass::end() {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Render) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return;
  }
  vkCmdEndRendering(slot->buffer);

  for (Texture handle : slot->active_render_color_textures) {
    TextureData* tex = impl_.textures_.get(handle);
    if (tex != nullptr && has_flag(tex->usage, TextureUsage::Sampled)) {
      transition_image(slot->buffer, tex->image, VK_IMAGE_ASPECT_COLOR_BIT, 0, tex->mip_levels, 0, tex->depth_or_layers,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT);
      tex->current_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
  }
  if (slot->active_render_depth_texture) {
    TextureData* dtex = impl_.textures_.get(slot->active_render_depth_texture);
    if (dtex != nullptr && has_flag(dtex->usage, TextureUsage::Sampled)) {
      transition_image(slot->buffer, dtex->image, aspect_mask_for(dtex->format), 0, dtex->mip_levels, 0,
        dtex->depth_or_layers, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT);
      dtex->current_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
  }
  slot->active_render_color_textures.clear();
  slot->active_render_depth_texture = {};
  slot->active_pass = PassKind::None;
}

void VulkanDevice::Impl::VulkanComputePass::bind_pipeline(ComputePipeline pipeline) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Compute || slot->sticky_error != Error::Ok) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines_.get(pipeline);
  if (cp == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  slot->bound_compute_pipeline = pipeline;
  vkCmdBindPipeline(slot->buffer, VK_PIPELINE_BIND_POINT_COMPUTE, cp->pipeline);
}

void VulkanDevice::Impl::VulkanComputePass::bind_group(uint32_t set, BindGroup group,
  std::span<const uint32_t> dynamic_offsets) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Compute || slot->sticky_error != Error::Ok) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines_.get(slot->bound_compute_pipeline);
  BindGroupData* bg = impl_.bind_groups_.get(group);
  if (cp == nullptr || set >= cp->bind_group_count) {
    slot->sticky_error = Error::BadState;
    return;
  }
  if (bg == nullptr) {
    slot->sticky_error = Error::BadHandle;
    return;
  }
  if (dynamic_offsets.size() != bg->dynamic_offset_count) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdBindDescriptorSets(slot->buffer, VK_PIPELINE_BIND_POINT_COMPUTE, cp->layout, set, 1, &bg->set,
    static_cast<uint32_t>(dynamic_offsets.size()), dynamic_offsets.empty() ? nullptr : dynamic_offsets.data());
}

void VulkanDevice::Impl::VulkanComputePass::push_uniform(std::span<const std::byte> data) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Compute || slot->sticky_error != Error::Ok) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines_.get(slot->bound_compute_pipeline);
  if (cp == nullptr || cp->push_uniform_size == 0 || data.empty() || data.size() > cp->push_uniform_size) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdPushConstants(slot->buffer, cp->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, static_cast<uint32_t>(data.size()),
    data.data());
}

void VulkanDevice::Impl::VulkanComputePass::dispatch(uint32_t groups_x, uint32_t groups_y, uint32_t groups_z) {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Compute || slot->sticky_error != Error::Ok) {
    return;
  }
  if (!slot->bound_compute_pipeline || groups_x == 0 || groups_y == 0 || groups_z == 0) {
    slot->sticky_error = Error::BadState;
    return;
  }
  vkCmdDispatch(slot->buffer, groups_x, groups_y, groups_z);
  slot->compute_dispatched = true;
}

void VulkanDevice::Impl::VulkanComputePass::end() {
  CommandSlot* slot = impl_.active_slot_;
  if (slot == nullptr || slot->active_pass != PassKind::Compute) {
    if (slot != nullptr && slot->sticky_error == Error::Ok) {
      slot->sticky_error = Error::BadState;
    }
    return;
  }
  if (slot->compute_dispatched) {
    VkMemoryBarrier2 barrier{
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .pNext = nullptr,
      .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      .srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
    };
    VkDependencyInfo dep{
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .pNext = nullptr,
      .dependencyFlags = 0,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &barrier,
      .bufferMemoryBarrierCount = 0,
      .pBufferMemoryBarriers = nullptr,
      .imageMemoryBarrierCount = 0,
      .pImageMemoryBarriers = nullptr,
    };
    vkCmdPipelineBarrier2(slot->buffer, &dep);
  }
  slot->active_pass = PassKind::None;
}

CommandBuffer* VulkanDevice::acquire_command_buffer() {
  if (impl_->context_.is_lost() || impl_->active_slot_ != nullptr) {
    return nullptr;
  }
  impl_->poll_submissions();
  impl_->flush_deferred_destroys();

  Impl::CommandSlot* chosen = nullptr;
  for (std::unique_ptr<Impl::CommandSlot>& slot : impl_->command_slots_) {
    if (!slot->in_flight) {
      chosen = slot.get();
      break;
    }
  }
  if (chosen == nullptr && impl_->command_slots_.size() < MAX_COMMAND_SLOTS) {
    chosen = impl_->allocate_command_slot();
  }
  if (chosen == nullptr) {
    Impl::CommandSlot* oldest = nullptr;
    for (std::unique_ptr<Impl::CommandSlot>& slot : impl_->command_slots_) {
      if (slot->in_flight && (oldest == nullptr || slot->submit_serial < oldest->submit_serial)) {
        oldest = slot.get();
      }
    }
    if (oldest == nullptr) {
      return nullptr;
    }
    const VkResult wait_res = vkWaitForFences(impl_->context_.device, 1, &oldest->fence, VK_TRUE, UINT64_MAX);
    if (wait_res != VK_SUCCESS) {
      (void)map_vk_result(impl_->context_, wait_res);
      return nullptr;
    }
    impl_->poll_submissions();
    impl_->flush_deferred_destroys();
    chosen = oldest;
  }

  if (vkResetCommandBuffer(chosen->buffer, 0) != VK_SUCCESS) {
    return nullptr;
  }
  const VkCommandBufferBeginInfo begin_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    .pInheritanceInfo = nullptr,
  };
  if (vkBeginCommandBuffer(chosen->buffer, &begin_info) != VK_SUCCESS) {
    return nullptr;
  }

  chosen->acquired_swapchains.clear();
  chosen->pending_readbacks.clear();
  chosen->active_render_color_textures.clear();
  chosen->active_render_depth_texture = {};
  chosen->active_pass = Impl::PassKind::None;
  chosen->sticky_error = Error::Ok;
  chosen->bound_graphics_pipeline = {};
  chosen->bound_compute_pipeline = {};
  chosen->index_buffer_bound = false;
  chosen->compute_dispatched = false;

  impl_->active_slot_ = chosen;
  return &impl_->command_buffer_;
}

Fence VulkanDevice::submit(CommandBuffer* cmd) {
  if (cmd != &impl_->command_buffer_ || impl_->active_slot_ == nullptr) {
    return {};
  }
  Impl::CommandSlot* slot = impl_->active_slot_;
  if (slot->active_pass != Impl::PassKind::None || slot->sticky_error != Error::Ok || impl_->context_.is_lost()) {
    return {};
  }

  for (Impl::AcquiredSwapchain& acq : slot->acquired_swapchains) {
    VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkAccessFlags2 src_access = 0;
    stage_access_for_layout(acq.current_layout, src_stage, src_access);
    transition_image(slot->buffer, acq.image, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1, acq.current_layout,
      VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, src_stage, src_access, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0);
    acq.current_layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  }

  VkResult res = vkEndCommandBuffer(slot->buffer);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  res = vkResetFences(impl_->context_.device, 1, &slot->fence);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  VkSemaphoreSubmitInfo wait_info{};
  VkSemaphoreSubmitInfo signal_info{};
  const bool has_swapchain = !slot->acquired_swapchains.empty();
  if (has_swapchain) {
    wait_info = VkSemaphoreSubmitInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .pNext = nullptr,
      .semaphore = slot->acquire_semaphore,
      .value = 0,
      .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      .deviceIndex = 0,
    };
    signal_info = VkSemaphoreSubmitInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .pNext = nullptr,
      .semaphore = slot->acquired_swapchains[0].render_complete,
      .value = 0,
      .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      .deviceIndex = 0,
    };
  }
  const VkCommandBufferSubmitInfo cmd_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
    .pNext = nullptr,
    .commandBuffer = slot->buffer,
    .deviceMask = 0,
  };
  const VkSubmitInfo2 submit_info{
    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
    .pNext = nullptr,
    .flags = 0,
    .waitSemaphoreInfoCount = has_swapchain ? 1u : 0u,
    .pWaitSemaphoreInfos = has_swapchain ? &wait_info : nullptr,
    .commandBufferInfoCount = 1,
    .pCommandBufferInfos = &cmd_info,
    .signalSemaphoreInfoCount = has_swapchain ? 1u : 0u,
    .pSignalSemaphoreInfos = has_swapchain ? &signal_info : nullptr,
  };

  res = vkQueueSubmit2(impl_->context_.queue, 1, &submit_info, slot->fence);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    impl_->active_slot_ = nullptr;
    return {};
  }

  const uint64_t serial = impl_->next_submit_serial_++;
  impl_->last_submitted_serial_ = serial;
  slot->submit_serial = serial;
  slot->in_flight = true;

  for (Readback rb_handle : slot->pending_readbacks) {
    Impl::ReadbackData* rb = impl_->readbacks_.get(rb_handle);
    if (rb != nullptr) {
      rb->submit_serial = serial;
      rb->submitted = true;
    }
  }

  if (has_swapchain) {
    const Impl::AcquiredSwapchain& acq = slot->acquired_swapchains[0];
    Impl::SurfaceData* surf = impl_->surfaces_.get(acq.surface_handle);
    if (surf != nullptr && surf->swapchain) {
      const VkSwapchainKHR vk_swapchain = surf->swapchain->handle();
      VkResult image_res = VK_SUCCESS;
      const VkPresentInfoKHR present_info{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .pNext = nullptr,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &acq.render_complete,
        .swapchainCount = 1,
        .pSwapchains = &vk_swapchain,
        .pImageIndices = &acq.image_index,
        .pResults = &image_res,
      };
      const VkResult present_res = vkQueuePresentKHR(impl_->context_.queue, &present_info);
      const VkResult effective = present_res == VK_SUCCESS ? image_res : present_res;
      if (effective == VK_SUBOPTIMAL_KHR || effective == VK_ERROR_OUT_OF_DATE_KHR) {
        surf->swapchain->mark_recreate_pending();
      } else if (effective != VK_SUCCESS) {
        (void)map_vk_result(impl_->context_, effective);
        impl_->active_slot_ = nullptr;
        return {};
      }
    }
  }

  impl_->active_slot_ = nullptr;
  return impl_->fences_.allocate(Impl::FenceData{serial});
}

Error VulkanDevice::cancel(CommandBuffer* cmd) {
  if (cmd != &impl_->command_buffer_ || impl_->active_slot_ == nullptr) {
    return Error::BadState;
  }
  Impl::CommandSlot* slot = impl_->active_slot_;
  if (slot->active_pass != Impl::PassKind::None) {
    return Error::BadState;
  }

  if (!slot->acquired_swapchains.empty()) {
    slot->acquire_semaphore_dirty = true;
    for (const Impl::AcquiredSwapchain& acq : slot->acquired_swapchains) {
      Impl::SurfaceData* surf = impl_->surfaces_.get(acq.surface_handle);
      if (surf != nullptr && surf->swapchain) {
        surf->swapchain->mark_recreate_pending();
      }
    }
  }
  for (Readback rb_handle : slot->pending_readbacks) {
    Impl::ReadbackData rb{};
    if (impl_->readbacks_.retire(rb_handle, rb)) {
      if (rb.buffer != VK_NULL_HANDLE && rb.allocation != VK_NULL_HANDLE) {
        vmaDestroyBuffer(impl_->context_.allocator, rb.buffer, rb.allocation);
      }
      impl_->readbacks_.reclaim(rb_handle);
    }
  }
  slot->pending_readbacks.clear();
  slot->acquired_swapchains.clear();
  impl_->release_stagings(*slot);

  if (impl_->context_.device != VK_NULL_HANDLE && !impl_->context_.is_lost()) {
    (void)vkResetCommandBuffer(slot->buffer, 0);
  }
  slot->sticky_error = Error::Ok;
  impl_->active_slot_ = nullptr;
  return Error::Ok;
}

bool VulkanDevice::is_signaled(Fence fence) const {
  const Impl::FenceData* data = impl_->fences_.get(fence);
  if (data == nullptr) {
    return false;
  }
  if (data->serial <= impl_->completed_serial_) {
    return true;
  }
  for (const std::unique_ptr<Impl::CommandSlot>& slot : impl_->command_slots_) {
    if (slot->in_flight && slot->submit_serial == data->serial) {
      return vkGetFenceStatus(impl_->context_.device, slot->fence) == VK_SUCCESS;
    }
  }
  return true;
}

void VulkanDevice::release(Fence fence) {
  Impl::FenceData data{};
  if (impl_->fences_.retire(fence, data)) {
    impl_->fences_.reclaim(fence);
  }
}

ReadbackStatus VulkanDevice::poll_readback(Readback readback, ReadbackFn on_data) {
  Impl::ReadbackData* rb = impl_->readbacks_.get(readback);
  if (rb == nullptr || !rb->submitted) {
    return ReadbackStatus::BadHandle;
  }
  impl_->poll_submissions();
  auto retire_readback = [this, readback]() {
    Impl::ReadbackData retired{};
    if (impl_->readbacks_.retire(readback, retired)) {
      if (retired.buffer != VK_NULL_HANDLE && retired.allocation != VK_NULL_HANDLE &&
        impl_->context_.allocator != VK_NULL_HANDLE) {
        vmaDestroyBuffer(impl_->context_.allocator, retired.buffer, retired.allocation);
      }
      impl_->readbacks_.reclaim(readback);
    }
  };
  if (impl_->context_.is_lost()) {
    retire_readback();
    return ReadbackStatus::Failed;
  }
  if (rb->submit_serial > impl_->completed_serial_) {
    return ReadbackStatus::Pending;
  }
  if (rb->mapped == nullptr) {
    retire_readback();
    return ReadbackStatus::Failed;
  }
  if (!rb->host_coherent) {
    (void)vmaInvalidateAllocation(impl_->context_.allocator, rb->allocation, 0, VK_WHOLE_SIZE);
  }
  if (on_data) {
    on_data(std::span<const std::byte>(static_cast<const std::byte*>(rb->mapped), static_cast<size_t>(rb->size)));
  }
  retire_readback();
  return ReadbackStatus::Ready;
}

} // namespace rhi::vulkan
