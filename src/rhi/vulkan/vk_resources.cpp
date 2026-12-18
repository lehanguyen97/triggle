#include "vk_device_impl.h"

#include "vk_translate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace rhi::vulkan {

bool VulkanDevice::Impl::create_descriptor_pool(VkDescriptorPool& out_pool) {
  const std::array<VkDescriptorPoolSize, 6> sizes{{
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, DESCRIPTOR_POOL_MAX_SETS * 2},
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, DESCRIPTOR_POOL_MAX_SETS},
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, DESCRIPTOR_POOL_MAX_SETS * 2},
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, DESCRIPTOR_POOL_MAX_SETS * 4},
    {VK_DESCRIPTOR_TYPE_SAMPLER, DESCRIPTOR_POOL_MAX_SETS * 2},
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, DESCRIPTOR_POOL_MAX_SETS},
  }};
  VkDescriptorPoolCreateInfo pool_ci{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
    .maxSets = DESCRIPTOR_POOL_MAX_SETS,
    .poolSizeCount = static_cast<uint32_t>(sizes.size()),
    .pPoolSizes = sizes.data(),
  };
  VkDescriptorPool pool = VK_NULL_HANDLE;
  const VkResult result = vkCreateDescriptorPool(context_.device, &pool_ci, nullptr, &pool);
  if (result != VK_SUCCESS) {
    (void)map_vk_result(context_, result);
    return false;
  }
  descriptor_pools_.push_back(pool);
  out_pool = pool;
  return true;
}

bool VulkanDevice::Impl::allocate_descriptor_set(VkDescriptorSetLayout layout, VkDescriptorSet& out_set,
  VkDescriptorPool& out_pool) {
  for (auto it = descriptor_pools_.rbegin(); it != descriptor_pools_.rend(); ++it) {
    VkDescriptorSetAllocateInfo alloc_info{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .pNext = nullptr,
      .descriptorPool = *it,
      .descriptorSetCount = 1,
      .pSetLayouts = &layout,
    };
    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkResult res = vkAllocateDescriptorSets(context_.device, &alloc_info, &set);
    if (res == VK_SUCCESS) {
      out_set = set;
      out_pool = *it;
      return true;
    }
    if (res != VK_ERROR_OUT_OF_POOL_MEMORY && res != VK_ERROR_FRAGMENTED_POOL) {
      (void)map_vk_result(context_, res);
      return false;
    }
  }
  VkDescriptorPool new_pool = VK_NULL_HANDLE;
  if (!create_descriptor_pool(new_pool)) {
    return false;
  }
  VkDescriptorSetAllocateInfo alloc_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
    .pNext = nullptr,
    .descriptorPool = new_pool,
    .descriptorSetCount = 1,
    .pSetLayouts = &layout,
  };
  VkDescriptorSet set = VK_NULL_HANDLE;
  const VkResult res = vkAllocateDescriptorSets(context_.device, &alloc_info, &set);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(context_, res);
    return false;
  }
  out_set = set;
  out_pool = new_pool;
  return true;
}

bool VulkanDevice::Impl::create_staging_buffer(uint64_t size, VkBufferUsageFlags usage, bool random_access,
  VkBuffer& out_buf, VmaAllocation& out_alloc, void*& out_mapped, bool& out_coherent) {
  const VkDeviceSize alloc_size = align_up(static_cast<VkDeviceSize>(size), BUFFER_ALIGNMENT);
  if (alloc_size == 0) {
    return false;
  }
  VkBufferCreateInfo buf_ci{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .size = alloc_size,
    .usage = usage,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
  };
  VmaAllocationCreateInfo alloc_ci{};
  alloc_ci.usage = VMA_MEMORY_USAGE_UNKNOWN;
  alloc_ci.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  alloc_ci.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  alloc_ci.flags =
    (random_access ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT) |
    VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  const VkResult res = vmaCreateBuffer(context_.allocator, &buf_ci, &alloc_ci, &out_buf, &out_alloc, &info);
  if (res != VK_SUCCESS || info.pMappedData == nullptr) {
    if (res == VK_SUCCESS) {
      vmaDestroyBuffer(context_.allocator, out_buf, out_alloc);
      out_buf = VK_NULL_HANDLE;
      out_alloc = VK_NULL_HANDLE;
    } else {
      (void)map_vk_result(context_, res);
    }
    return false;
  }
  out_mapped = info.pMappedData;
  VkMemoryPropertyFlags mem_flags = 0;
  vmaGetAllocationMemoryProperties(context_.allocator, out_alloc, &mem_flags);
  out_coherent = (mem_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
  return true;
}

void VulkanDevice::Impl::destroy_deferred_entry(DeferredDestroy& entry) {
  if (context_.device == VK_NULL_HANDLE) {
    return;
  }
  switch (entry.kind) {
  case DeferredKind::Surface:
    if (entry.surface.swapchain) {
      entry.surface.swapchain->shutdown();
      entry.surface.swapchain.reset();
    }
    surfaces_.reclaim(Surface{entry.handle_raw});
    break;
  case DeferredKind::Buffer:
    if (entry.buffer.buffer != VK_NULL_HANDLE && entry.buffer.allocation != VK_NULL_HANDLE &&
      context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, entry.buffer.buffer, entry.buffer.allocation);
    }
    buffers_.reclaim(Buffer{entry.handle_raw});
    break;
  case DeferredKind::Texture:
    if (entry.texture.view != VK_NULL_HANDLE) {
      vkDestroyImageView(context_.device, entry.texture.view, nullptr);
    }
    if (entry.texture.image != VK_NULL_HANDLE && entry.texture.allocation != VK_NULL_HANDLE &&
      context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyImage(context_.allocator, entry.texture.image, entry.texture.allocation);
    }
    textures_.reclaim(Texture{entry.handle_raw});
    break;
  case DeferredKind::Sampler:
    if (entry.sampler.sampler != VK_NULL_HANDLE) {
      vkDestroySampler(context_.device, entry.sampler.sampler, nullptr);
    }
    samplers_.reclaim(Sampler{entry.handle_raw});
    break;
  case DeferredKind::Shader:
    if (entry.shader.module != VK_NULL_HANDLE) {
      vkDestroyShaderModule(context_.device, entry.shader.module, nullptr);
    }
    shaders_.reclaim(Shader{entry.handle_raw});
    break;
  case DeferredKind::BindGroupLayout:
    if (entry.bind_group_layout.layout != VK_NULL_HANDLE) {
      vkDestroyDescriptorSetLayout(context_.device, entry.bind_group_layout.layout, nullptr);
    }
    bind_group_layouts_.reclaim(BindGroupLayout{entry.handle_raw});
    break;
  case DeferredKind::BindGroup:
    if (entry.bind_group.set != VK_NULL_HANDLE && entry.bind_group.pool != VK_NULL_HANDLE) {
      (void)vkFreeDescriptorSets(context_.device, entry.bind_group.pool, 1, &entry.bind_group.set);
    }
    bind_groups_.reclaim(BindGroup{entry.handle_raw});
    break;
  case DeferredKind::GraphicsPipeline:
    if (entry.graphics_pipeline.pipeline != VK_NULL_HANDLE) {
      vkDestroyPipeline(context_.device, entry.graphics_pipeline.pipeline, nullptr);
    }
    if (entry.graphics_pipeline.layout != VK_NULL_HANDLE) {
      vkDestroyPipelineLayout(context_.device, entry.graphics_pipeline.layout, nullptr);
    }
    graphics_pipelines_.reclaim(GraphicsPipeline{entry.handle_raw});
    break;
  case DeferredKind::ComputePipeline:
    if (entry.compute_pipeline.pipeline != VK_NULL_HANDLE) {
      vkDestroyPipeline(context_.device, entry.compute_pipeline.pipeline, nullptr);
    }
    if (entry.compute_pipeline.layout != VK_NULL_HANDLE) {
      vkDestroyPipelineLayout(context_.device, entry.compute_pipeline.layout, nullptr);
    }
    compute_pipelines_.reclaim(ComputePipeline{entry.handle_raw});
    break;
  case DeferredKind::Readback:
    if (entry.readback.buffer != VK_NULL_HANDLE && entry.readback.allocation != VK_NULL_HANDLE &&
      context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, entry.readback.buffer, entry.readback.allocation);
    }
    readbacks_.reclaim(Readback{entry.handle_raw});
    break;
  }
}

void VulkanDevice::Impl::enqueue_destroy(DeferredDestroy&& entry) {
  entry.retire_after_serial = active_slot_ != nullptr ? next_submit_serial_ : last_submitted_serial_;
  if (entry.retire_after_serial <= completed_serial_ && active_slot_ == nullptr) {
    destroy_deferred_entry(entry);
    return;
  }
  deferred_destroys_.push_back(std::move(entry));
}

void VulkanDevice::Impl::flush_deferred_destroys() {
  size_t write = 0;
  for (size_t i = 0; i < deferred_destroys_.size(); ++i) {
    if (deferred_destroys_[i].retire_after_serial <= completed_serial_) {
      destroy_deferred_entry(deferred_destroys_[i]);
    } else {
      if (write != i) {
        deferred_destroys_[write] = std::move(deferred_destroys_[i]);
      }
      ++write;
    }
  }
  deferred_destroys_.resize(write);
}

Surface VulkanDevice::create_surface(SDL_Window* window) {
  if (window == nullptr || impl_->context_.is_lost()) {
    return {};
  }
  auto swapchain = std::make_unique<VulkanSwapchain>(impl_->context_);
  if (swapchain->init(window) != Error::Ok) {
    return {};
  }
  return impl_->surfaces_.allocate(Impl::SurfaceData{std::move(swapchain)});
}

Error VulkanDevice::resize_surface(Surface surface, uint32_t width, uint32_t height) {
  if (impl_->context_.is_lost()) {
    return Error::DeviceLost;
  }
  if (impl_->active_slot_ != nullptr) {
    return Error::BadState;
  }
  Impl::SurfaceData* data = impl_->surfaces_.get(surface);
  if (data == nullptr || !data->swapchain) {
    return Error::BadHandle;
  }
  return data->swapchain->resize(width, height);
}

Format VulkanDevice::surface_format(Surface surface) const {
  const Impl::SurfaceData* data = impl_->surfaces_.get(surface);
  if (data == nullptr || !data->swapchain) {
    return Format::Undefined;
  }
  return data->swapchain->rhi_format();
}

void VulkanDevice::destroy(Surface surface) {
  Impl::SurfaceData data{};
  if (!impl_->surfaces_.retire(surface, data)) {
    return;
  }
  // Present operations are not tracked by the submit fence, and the caller may destroy the
  // SDL_Window immediately after destroy(surface), so drain the device and tear down synchronously.
  if (impl_->context_.device != VK_NULL_HANDLE && !impl_->context_.is_lost()) {
    (void)vkDeviceWaitIdle(impl_->context_.device);
  }
  if (data.swapchain) {
    data.swapchain->shutdown();
    data.swapchain.reset();
  }
  impl_->surfaces_.reclaim(surface);
}

Buffer VulkanDevice::create_buffer(const BufferDesc& desc) {
  if (impl_->context_.is_lost() || desc.size == 0 || desc.usage == BufferUsage::None) {
    return {};
  }
  const VkDeviceSize alloc_size = align_up(static_cast<VkDeviceSize>(desc.size), BUFFER_ALIGNMENT);
  if (alloc_size == 0) {
    return {};
  }
  VkBufferUsageFlags usage = 0;
  if (has_flag(desc.usage, BufferUsage::Vertex)) {
    usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::Index)) {
    usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::Uniform)) {
    usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::Storage)) {
    usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::CopySrc)) {
    usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::CopyDst)) {
    usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  }
  if (has_flag(desc.usage, BufferUsage::Indirect)) {
    usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  }
  if (usage == 0) {
    return {};
  }

  VkBufferCreateInfo buf_ci{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .size = alloc_size,
    .usage = usage,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
  };
  VmaAllocationCreateInfo alloc_ci{};
  alloc_ci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

  VkBuffer buffer = VK_NULL_HANDLE;
  VmaAllocation allocation = VK_NULL_HANDLE;
  const VkResult res =
    vmaCreateBuffer(impl_->context_.allocator, &buf_ci, &alloc_ci, &buffer, &allocation, nullptr);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }
  Impl::BufferData data{};
  data.buffer = buffer;
  data.allocation = allocation;
  data.size = desc.size;
  data.usage = desc.usage;
  const Buffer handle = impl_->buffers_.allocate(std::move(data));
  if (!handle) {
    vmaDestroyBuffer(impl_->context_.allocator, buffer, allocation);
  }
  return handle;
}

Texture VulkanDevice::create_texture(const TextureDesc& desc) {
  if (impl_->context_.is_lost() || desc.format == Format::Undefined || desc.width == 0 || desc.height == 0 ||
    desc.depth_or_layers == 0 || desc.mip_levels == 0 || desc.sample_count != 1 || desc.usage == TextureUsage::None) {
    return {};
  }
  if (desc.dimension == TextureDimension::Cube && (desc.depth_or_layers % 6 != 0)) {
    return {};
  }
  const VkFormat vk_format = rhi_format_to_vk(desc.format);
  if (vk_format == VK_FORMAT_UNDEFINED) {
    return {};
  }

  VkImageUsageFlags usage = 0;
  VkFormatFeatureFlags required_features = 0;
  if (has_flag(desc.usage, TextureUsage::Sampled)) {
    usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    required_features |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
  }
  if (has_flag(desc.usage, TextureUsage::Storage)) {
    usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    required_features |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
  }
  if (has_flag(desc.usage, TextureUsage::ColorTarget)) {
    if (is_depth_format(desc.format)) {
      return {};
    }
    usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    required_features |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
  }
  if (has_flag(desc.usage, TextureUsage::DepthStencil)) {
    if (!is_depth_format(desc.format)) {
      return {};
    }
    usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    required_features |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
  }
  if (has_flag(desc.usage, TextureUsage::CopySrc)) {
    usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    required_features |= VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
  }
  if (has_flag(desc.usage, TextureUsage::CopyDst)) {
    usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    required_features |= VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  }

  VkFormatProperties fmt_props{};
  vkGetPhysicalDeviceFormatProperties(impl_->context_.physical_device, vk_format, &fmt_props);
  if ((fmt_props.optimalTilingFeatures & required_features) != required_features) {
    return {};
  }

  const bool is_3d = desc.dimension == TextureDimension::D3;
  VkImageCreateInfo img_ci{
    .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
    .pNext = nullptr,
    .flags = desc.dimension == TextureDimension::Cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : VkImageCreateFlags{0},
    .imageType = is_3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
    .format = vk_format,
    .extent{desc.width, desc.height, is_3d ? desc.depth_or_layers : 1u},
    .mipLevels = desc.mip_levels,
    .arrayLayers = is_3d ? 1u : desc.depth_or_layers,
    .samples = VK_SAMPLE_COUNT_1_BIT,
    .tiling = VK_IMAGE_TILING_OPTIMAL,
    .usage = usage,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
    .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };
  VmaAllocationCreateInfo alloc_ci{};
  alloc_ci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

  VkImage image = VK_NULL_HANDLE;
  VmaAllocation allocation = VK_NULL_HANDLE;
  VkResult res = vmaCreateImage(impl_->context_.allocator, &img_ci, &alloc_ci, &image, &allocation, nullptr);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D;
  switch (desc.dimension) {
  case TextureDimension::D2:
    view_type = VK_IMAGE_VIEW_TYPE_2D;
    break;
  case TextureDimension::D2Array:
    view_type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    break;
  case TextureDimension::Cube:
    view_type = VK_IMAGE_VIEW_TYPE_CUBE;
    break;
  case TextureDimension::D3:
    view_type = VK_IMAGE_VIEW_TYPE_3D;
    break;
  }

  VkImageViewCreateInfo view_ci{
    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .image = image,
    .viewType = view_type,
    .format = vk_format,
    .components{},
    .subresourceRange{
      .aspectMask = is_depth_format(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = desc.mip_levels,
      .baseArrayLayer = 0,
      .layerCount = is_3d ? 1u : desc.depth_or_layers,
    },
  };
  VkImageView view = VK_NULL_HANDLE;
  res = vkCreateImageView(impl_->context_.device, &view_ci, nullptr, &view);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    vmaDestroyImage(impl_->context_.allocator, image, allocation);
    return {};
  }

  Impl::TextureData data{};
  data.image = image;
  data.allocation = allocation;
  data.view = view;
  data.format = desc.format;
  data.dimension = desc.dimension;
  data.width = desc.width;
  data.height = desc.height;
  data.depth_or_layers = desc.depth_or_layers;
  data.mip_levels = desc.mip_levels;
  data.usage = desc.usage;
  data.current_layout = VK_IMAGE_LAYOUT_UNDEFINED;

  const Texture handle = impl_->textures_.allocate(std::move(data));
  if (!handle || (handle.raw & SWAPCHAIN_TEXTURE_BIT) != 0) {
    if (handle) {
      Impl::TextureData tmp{};
      impl_->textures_.retire(handle, tmp);
      impl_->textures_.reclaim(handle);
    }
    vkDestroyImageView(impl_->context_.device, view, nullptr);
    vmaDestroyImage(impl_->context_.allocator, image, allocation);
    return {};
  }
  return handle;
}

Sampler VulkanDevice::create_sampler(const SamplerDesc& desc) {
  if (impl_->context_.is_lost()) {
    return {};
  }
  const bool want_aniso = desc.max_anisotropy > 1.0f && impl_->context_.anisotropy_enabled;
  const float max_aniso = want_aniso ? std::min(desc.max_anisotropy, impl_->context_.max_sampler_anisotropy) : 1.0f;
  VkSamplerCreateInfo ci{
    .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .magFilter = filter_to_vk(desc.mag_filter),
    .minFilter = filter_to_vk(desc.min_filter),
    .mipmapMode = mipmap_mode_to_vk(desc.mipmap_mode),
    .addressModeU = address_mode_to_vk(desc.address_u),
    .addressModeV = address_mode_to_vk(desc.address_v),
    .addressModeW = address_mode_to_vk(desc.address_w),
    .mipLodBias = 0.0f,
    .anisotropyEnable = want_aniso ? VK_TRUE : VK_FALSE,
    .maxAnisotropy = max_aniso,
    .compareEnable = desc.compare_enable ? VK_TRUE : VK_FALSE,
    .compareOp = compare_op_to_vk(desc.compare_op),
    .minLod = desc.min_lod,
    .maxLod = desc.mipmap_mode == MipmapMode::None ? 0.0f : desc.max_lod,
    .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE,
    .unnormalizedCoordinates = VK_FALSE,
  };
  VkSampler sampler = VK_NULL_HANDLE;
  const VkResult res = vkCreateSampler(impl_->context_.device, &ci, nullptr, &sampler);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }
  const Sampler handle = impl_->samplers_.allocate(Impl::SamplerData{sampler});
  if (!handle) {
    vkDestroySampler(impl_->context_.device, sampler, nullptr);
  }
  return handle;
}

Shader VulkanDevice::create_shader(const ShaderDesc& desc) {
  if (impl_->context_.is_lost() || !validate_spirv_header(desc.code)) {
    return {};
  }
  if (desc.code.size() > std::numeric_limits<uint32_t>::max()) {
    return {};
  }

  std::vector<uint32_t> aligned_words;
  const uint32_t* code_ptr = nullptr;
  if (reinterpret_cast<uintptr_t>(desc.code.data()) % alignof(uint32_t) == 0) {
    code_ptr = reinterpret_cast<const uint32_t*>(desc.code.data());
  } else {
    aligned_words.resize(desc.code.size() / sizeof(uint32_t));
    std::memcpy(aligned_words.data(), desc.code.data(), desc.code.size());
    code_ptr = aligned_words.data();
  }

  VkShaderModuleCreateInfo ci{
    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .codeSize = desc.code.size(),
    .pCode = code_ptr,
  };
  VkShaderModule module = VK_NULL_HANDLE;
  const VkResult res = vkCreateShaderModule(impl_->context_.device, &ci, nullptr, &module);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }
  const Shader handle = impl_->shaders_.allocate(Impl::ShaderData{module});
  if (!handle) {
    vkDestroyShaderModule(impl_->context_.device, module, nullptr);
  }
  return handle;
}

BindGroupLayout VulkanDevice::create_bind_group_layout(const BindGroupLayoutDesc& desc) {
  if (impl_->context_.is_lost()) {
    return {};
  }
  std::vector<VkDescriptorSetLayoutBinding> vk_bindings;
  vk_bindings.reserve(desc.entries.size());
  uint32_t dynamic_count = 0;

  for (size_t i = 0; i < desc.entries.size(); ++i) {
    const BindingDesc& entry = desc.entries[i];
    if (entry.visibility == ShaderStage::None) {
      return {};
    }
    for (size_t j = 0; j < i; ++j) {
      if (desc.entries[j].binding == entry.binding) {
        return {};
      }
    }
    const VkDescriptorType vk_type = binding_type_to_vk(entry.type);
    if (vk_type == VK_DESCRIPTOR_TYPE_MAX_ENUM) {
      return {};
    }
    if (entry.type == BindingType::UniformBufferDynamic) {
      ++dynamic_count;
    }
    vk_bindings.push_back(VkDescriptorSetLayoutBinding{
      .binding = entry.binding,
      .descriptorType = vk_type,
      .descriptorCount = 1,
      .stageFlags = shader_stage_to_vk(entry.visibility),
      .pImmutableSamplers = nullptr,
    });
  }

  VkDescriptorSetLayoutCreateInfo ci{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .bindingCount = static_cast<uint32_t>(vk_bindings.size()),
    .pBindings = vk_bindings.empty() ? nullptr : vk_bindings.data(),
  };
  VkDescriptorSetLayout layout = VK_NULL_HANDLE;
  const VkResult res = vkCreateDescriptorSetLayout(impl_->context_.device, &ci, nullptr, &layout);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  Impl::BindGroupLayoutData data{};
  data.layout = layout;
  data.entries.assign(desc.entries.begin(), desc.entries.end());
  data.dynamic_offset_count = dynamic_count;
  const BindGroupLayout handle = impl_->bind_group_layouts_.allocate(std::move(data));
  if (!handle) {
    vkDestroyDescriptorSetLayout(impl_->context_.device, layout, nullptr);
  }
  return handle;
}

BindGroup VulkanDevice::create_bind_group(const BindGroupDesc& desc) {
  if (impl_->context_.is_lost()) {
    return {};
  }
  Impl::BindGroupLayoutData* layout_data = impl_->bind_group_layouts_.get(desc.layout);
  if (layout_data == nullptr) {
    return {};
  }
  if (desc.entries.size() != layout_data->entries.size()) {
    return {};
  }

  std::vector<VkDescriptorBufferInfo> buf_infos;
  std::vector<VkDescriptorImageInfo> img_infos;
  buf_infos.reserve(desc.entries.size());
  img_infos.reserve(desc.entries.size());

  struct PendingWrite {
    uint32_t binding;
    VkDescriptorType type;
    bool is_buffer;
    size_t info_index;
  };
  std::vector<PendingWrite> pending_writes;
  pending_writes.reserve(desc.entries.size());

  for (const BindingDesc& spec : layout_data->entries) {
    const BindGroupEntry* found = nullptr;
    for (const BindGroupEntry& e : desc.entries) {
      if (e.binding == spec.binding) {
        if (found != nullptr) {
          return {};
        }
        found = &e;
      }
    }
    if (found == nullptr) {
      return {};
    }

    switch (spec.type) {
    case BindingType::UniformBuffer:
    case BindingType::UniformBufferDynamic:
    case BindingType::StorageBuffer:
    case BindingType::StorageBufferReadOnly: {
      Impl::BufferData* buf = impl_->buffers_.get(found->buffer);
      if (buf == nullptr || found->offset > buf->size) {
        return {};
      }
      const bool is_uniform =
        spec.type == BindingType::UniformBuffer || spec.type == BindingType::UniformBufferDynamic;
      if (is_uniform && !has_flag(buf->usage, BufferUsage::Uniform)) {
        return {};
      }
      if (!is_uniform && !has_flag(buf->usage, BufferUsage::Storage)) {
        return {};
      }
      const uint64_t range = found->size == 0 ? (buf->size - found->offset) : found->size;
      if (range == 0 || range > buf->size - found->offset) {
        return {};
      }
      buf_infos.push_back(VkDescriptorBufferInfo{
        .buffer = buf->buffer,
        .offset = found->offset,
        .range = range,
      });
      pending_writes.push_back({spec.binding, binding_type_to_vk(spec.type), true, buf_infos.size() - 1});
      break;
    }
    case BindingType::SampledTexture:
    case BindingType::StorageTexture: {
      Impl::TextureData* tex = impl_->textures_.get(found->texture);
      if (tex == nullptr) {
        return {};
      }
      const bool is_storage = spec.type == BindingType::StorageTexture;
      if (is_storage && !has_flag(tex->usage, TextureUsage::Storage)) {
        return {};
      }
      if (!is_storage && !has_flag(tex->usage, TextureUsage::Sampled)) {
        return {};
      }
      img_infos.push_back(VkDescriptorImageInfo{
        .sampler = VK_NULL_HANDLE,
        .imageView = tex->view,
        .imageLayout = is_storage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      });
      pending_writes.push_back({spec.binding, binding_type_to_vk(spec.type), false, img_infos.size() - 1});
      break;
    }
    case BindingType::Sampler: {
      Impl::SamplerData* sm = impl_->samplers_.get(found->sampler);
      if (sm == nullptr) {
        return {};
      }
      img_infos.push_back(VkDescriptorImageInfo{
        .sampler = sm->sampler,
        .imageView = VK_NULL_HANDLE,
        .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      });
      pending_writes.push_back({spec.binding, VK_DESCRIPTOR_TYPE_SAMPLER, false, img_infos.size() - 1});
      break;
    }
    }
  }

  VkDescriptorSet set = VK_NULL_HANDLE;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  if (!impl_->allocate_descriptor_set(layout_data->layout, set, pool)) {
    return {};
  }

  std::vector<VkWriteDescriptorSet> writes;
  writes.reserve(pending_writes.size());
  for (const PendingWrite& pw : pending_writes) {
    writes.push_back(VkWriteDescriptorSet{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .pNext = nullptr,
      .dstSet = set,
      .dstBinding = pw.binding,
      .dstArrayElement = 0,
      .descriptorCount = 1,
      .descriptorType = pw.type,
      .pImageInfo = pw.is_buffer ? nullptr : &img_infos[pw.info_index],
      .pBufferInfo = pw.is_buffer ? &buf_infos[pw.info_index] : nullptr,
      .pTexelBufferView = nullptr,
    });
  }
  if (!writes.empty()) {
    vkUpdateDescriptorSets(impl_->context_.device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
  }

  Impl::BindGroupData data{};
  data.set = set;
  data.pool = pool;
  data.layout_handle = desc.layout;
  data.dynamic_offset_count = layout_data->dynamic_offset_count;
  const BindGroup handle = impl_->bind_groups_.allocate(std::move(data));
  if (!handle) {
    (void)vkFreeDescriptorSets(impl_->context_.device, pool, 1, &set);
  }
  return handle;
}

GraphicsPipeline VulkanDevice::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
  if (impl_->context_.is_lost() || desc.sample_count != 1) {
    return {};
  }
  if (validate_pipeline_bind_groups(desc.bind_group_layouts.size(), desc.push_uniform_size) != Error::Ok) {
    return {};
  }
  if (desc.push_uniform_size > 0 && desc.push_uniform_stages == ShaderStage::None) {
    return {};
  }
  if (desc.raster.fill == FillMode::Line && !impl_->context_.fill_mode_non_solid_enabled) {
    return {};
  }

  Impl::ShaderData* vs = impl_->shaders_.get(desc.vertex_shader);
  if (vs == nullptr || desc.vertex_entry == nullptr || desc.vertex_entry[0] == '\0') {
    return {};
  }
  Impl::ShaderData* fs = nullptr;
  if (desc.fragment_shader) {
    fs = impl_->shaders_.get(desc.fragment_shader);
    if (fs == nullptr || desc.fragment_entry == nullptr || desc.fragment_entry[0] == '\0') {
      return {};
    }
  }

  std::vector<VkDescriptorSetLayout> set_layouts;
  set_layouts.reserve(desc.bind_group_layouts.size());
  for (BindGroupLayout bgl : desc.bind_group_layouts) {
    Impl::BindGroupLayoutData* bgl_data = impl_->bind_group_layouts_.get(bgl);
    if (bgl_data == nullptr) {
      return {};
    }
    set_layouts.push_back(bgl_data->layout);
  }

  VkPushConstantRange push_range{};
  VkShaderStageFlags push_stages = 0;
  if (desc.push_uniform_size > 0) {
    push_stages = shader_stage_to_vk(desc.push_uniform_stages);
    if (push_stages == 0) {
      return {};
    }
    push_range = VkPushConstantRange{
      .stageFlags = push_stages,
      .offset = 0,
      .size = desc.push_uniform_size,
    };
  }

  VkPipelineLayoutCreateInfo layout_ci{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .setLayoutCount = static_cast<uint32_t>(set_layouts.size()),
    .pSetLayouts = set_layouts.empty() ? nullptr : set_layouts.data(),
    .pushConstantRangeCount = desc.push_uniform_size > 0 ? 1u : 0u,
    .pPushConstantRanges = desc.push_uniform_size > 0 ? &push_range : nullptr,
  };
  VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
  VkResult res = vkCreatePipelineLayout(impl_->context_.device, &layout_ci, nullptr, &pipeline_layout);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  std::vector<VkVertexInputBindingDescription> bindings;
  std::vector<VkVertexInputAttributeDescription> attributes;
  bindings.reserve(desc.vertex_layouts.size());
  for (uint32_t binding_index = 0; binding_index < desc.vertex_layouts.size(); ++binding_index) {
    const VertexBufferLayout& vl = desc.vertex_layouts[binding_index];
    bindings.push_back(VkVertexInputBindingDescription{
      .binding = binding_index,
      .stride = vl.stride,
      .inputRate = vl.step_mode == VertexStepMode::Instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX,
    });
    for (const VertexAttribute& attr : vl.attributes) {
      const VkFormat fmt = vertex_format_to_vk(attr.format);
      if (fmt == VK_FORMAT_UNDEFINED) {
        vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
        return {};
      }
      attributes.push_back(VkVertexInputAttributeDescription{
        .location = attr.location,
        .binding = binding_index,
        .format = fmt,
        .offset = attr.offset,
      });
    }
  }

  VkPipelineVertexInputStateCreateInfo vertex_input{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size()),
    .pVertexBindingDescriptions = bindings.empty() ? nullptr : bindings.data(),
    .vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size()),
    .pVertexAttributeDescriptions = attributes.empty() ? nullptr : attributes.data(),
  };

  VkPipelineInputAssemblyStateCreateInfo input_assembly{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .topology = topology_to_vk(desc.raster.topology),
    .primitiveRestartEnable = VK_FALSE,
  };

  const std::array<VkDynamicState, 2> dynamic_states{{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}};
  VkPipelineViewportStateCreateInfo viewport_state{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .viewportCount = 1,
    .pViewports = nullptr,
    .scissorCount = 1,
    .pScissors = nullptr,
  };
  VkPipelineDynamicStateCreateInfo dynamic_state{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .dynamicStateCount = static_cast<uint32_t>(dynamic_states.size()),
    .pDynamicStates = dynamic_states.data(),
  };

  const bool has_bias = desc.depth_stencil.depth_bias != 0.0f || desc.depth_stencil.depth_bias_slope != 0.0f;
  VkPipelineRasterizationStateCreateInfo rasterization{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .depthClampEnable = VK_FALSE,
    .rasterizerDiscardEnable = VK_FALSE,
    .polygonMode = desc.raster.fill == FillMode::Line ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL,
    .cullMode = cull_mode_to_vk(desc.raster.cull),
    .frontFace = front_face_to_vk(desc.raster.front_face),
    .depthBiasEnable = has_bias ? VK_TRUE : VK_FALSE,
    .depthBiasConstantFactor = desc.depth_stencil.depth_bias,
    .depthBiasClamp = 0.0f,
    .depthBiasSlopeFactor = desc.depth_stencil.depth_bias_slope,
    .lineWidth = 1.0f,
  };

  VkPipelineMultisampleStateCreateInfo multisample{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    .sampleShadingEnable = VK_FALSE,
    .minSampleShading = 0.0f,
    .pSampleMask = nullptr,
    .alphaToCoverageEnable = VK_FALSE,
    .alphaToOneEnable = VK_FALSE,
  };

  std::vector<VkFormat> color_formats;
  std::vector<Format> rhi_color_formats;
  std::vector<VkPipelineColorBlendAttachmentState> blend_attachments;
  color_formats.reserve(desc.color_targets.size());
  rhi_color_formats.reserve(desc.color_targets.size());
  blend_attachments.reserve(desc.color_targets.size());

  for (const ColorTargetDesc& ct : desc.color_targets) {
    const VkFormat vk_fmt = rhi_format_to_vk(ct.format);
    if (vk_fmt == VK_FORMAT_UNDEFINED || is_depth_format(ct.format)) {
      vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
      return {};
    }
    color_formats.push_back(vk_fmt);
    rhi_color_formats.push_back(ct.format);
    blend_attachments.push_back(VkPipelineColorBlendAttachmentState{
      .blendEnable = ct.blend.enabled ? VK_TRUE : VK_FALSE,
      .srcColorBlendFactor = blend_factor_to_vk(ct.blend.src_color),
      .dstColorBlendFactor = blend_factor_to_vk(ct.blend.dst_color),
      .colorBlendOp = blend_op_to_vk(ct.blend.color_op),
      .srcAlphaBlendFactor = blend_factor_to_vk(ct.blend.src_alpha),
      .dstAlphaBlendFactor = blend_factor_to_vk(ct.blend.dst_alpha),
      .alphaBlendOp = blend_op_to_vk(ct.blend.alpha_op),
      .colorWriteMask = static_cast<VkColorComponentFlags>(ct.blend.write_mask & 0xFu),
    });
  }

  VkPipelineColorBlendStateCreateInfo color_blend{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .logicOpEnable = VK_FALSE,
    .logicOp = VK_LOGIC_OP_NO_OP,
    .attachmentCount = static_cast<uint32_t>(blend_attachments.size()),
    .pAttachments = blend_attachments.empty() ? nullptr : blend_attachments.data(),
    .blendConstants{0.0f, 0.0f, 0.0f, 0.0f},
  };

  VkFormat depth_vk_format = VK_FORMAT_UNDEFINED;
  VkFormat stencil_vk_format = VK_FORMAT_UNDEFINED;
  VkPipelineDepthStencilStateCreateInfo depth_stencil{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .depthTestEnable = desc.depth_stencil.depth_test ? VK_TRUE : VK_FALSE,
    .depthWriteEnable = desc.depth_stencil.depth_write ? VK_TRUE : VK_FALSE,
    .depthCompareOp = compare_op_to_vk(desc.depth_stencil.depth_compare),
    .depthBoundsTestEnable = VK_FALSE,
    .stencilTestEnable = VK_FALSE,
    .front{},
    .back{},
    .minDepthBounds = 0.0f,
    .maxDepthBounds = 1.0f,
  };
  if (desc.depth_stencil.format != Format::Undefined) {
    if (!is_depth_format(desc.depth_stencil.format)) {
      vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
      return {};
    }
    depth_vk_format = rhi_format_to_vk(desc.depth_stencil.format);
    if (has_stencil_format(desc.depth_stencil.format)) {
      stencil_vk_format = depth_vk_format;
    }
  }

  VkPipelineRenderingCreateInfo rendering{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
    .pNext = nullptr,
    .viewMask = 0,
    .colorAttachmentCount = static_cast<uint32_t>(color_formats.size()),
    .pColorAttachmentFormats = color_formats.empty() ? nullptr : color_formats.data(),
    .depthAttachmentFormat = depth_vk_format,
    .stencilAttachmentFormat = stencil_vk_format,
  };

  std::vector<VkPipelineShaderStageCreateInfo> stages;
  stages.push_back(VkPipelineShaderStageCreateInfo{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .stage = VK_SHADER_STAGE_VERTEX_BIT,
    .module = vs->module,
    .pName = desc.vertex_entry,
    .pSpecializationInfo = nullptr,
  });
  if (fs != nullptr) {
    stages.push_back(VkPipelineShaderStageCreateInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .module = fs->module,
      .pName = desc.fragment_entry,
      .pSpecializationInfo = nullptr,
    });
  }

  VkGraphicsPipelineCreateInfo gp_ci{
    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
    .pNext = &rendering,
    .flags = 0,
    .stageCount = static_cast<uint32_t>(stages.size()),
    .pStages = stages.data(),
    .pVertexInputState = &vertex_input,
    .pInputAssemblyState = &input_assembly,
    .pTessellationState = nullptr,
    .pViewportState = &viewport_state,
    .pRasterizationState = &rasterization,
    .pMultisampleState = &multisample,
    .pDepthStencilState = desc.depth_stencil.format != Format::Undefined ? &depth_stencil : nullptr,
    .pColorBlendState = &color_blend,
    .pDynamicState = &dynamic_state,
    .layout = pipeline_layout,
    .renderPass = VK_NULL_HANDLE,
    .subpass = 0,
    .basePipelineHandle = VK_NULL_HANDLE,
    .basePipelineIndex = -1,
  };

  VkPipeline pipeline = VK_NULL_HANDLE;
  res = vkCreateGraphicsPipelines(impl_->context_.device, VK_NULL_HANDLE, 1, &gp_ci, nullptr, &pipeline);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
    return {};
  }

  Impl::GraphicsPipelineData data{};
  data.pipeline = pipeline;
  data.layout = pipeline_layout;
  data.push_uniform_size = desc.push_uniform_size;
  data.push_uniform_stages = push_stages;
  data.color_formats = std::move(rhi_color_formats);
  data.depth_format = desc.depth_stencil.format;
  data.bind_group_count = static_cast<uint32_t>(desc.bind_group_layouts.size());

  const GraphicsPipeline handle = impl_->graphics_pipelines_.allocate(std::move(data));
  if (!handle) {
    vkDestroyPipeline(impl_->context_.device, pipeline, nullptr);
    vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
  }
  return handle;
}

ComputePipeline VulkanDevice::create_compute_pipeline(const ComputePipelineDesc& desc) {
  if (impl_->context_.is_lost()) {
    return {};
  }
  if (validate_pipeline_bind_groups(desc.bind_group_layouts.size(), desc.push_uniform_size) != Error::Ok) {
    return {};
  }
  Impl::ShaderData* cs = impl_->shaders_.get(desc.compute_shader);
  if (cs == nullptr || desc.entry == nullptr || desc.entry[0] == '\0') {
    return {};
  }

  std::vector<VkDescriptorSetLayout> set_layouts;
  set_layouts.reserve(desc.bind_group_layouts.size());
  for (BindGroupLayout bgl : desc.bind_group_layouts) {
    Impl::BindGroupLayoutData* bgl_data = impl_->bind_group_layouts_.get(bgl);
    if (bgl_data == nullptr) {
      return {};
    }
    set_layouts.push_back(bgl_data->layout);
  }

  VkPushConstantRange push_range{
    .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
    .offset = 0,
    .size = desc.push_uniform_size,
  };
  VkPipelineLayoutCreateInfo layout_ci{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .setLayoutCount = static_cast<uint32_t>(set_layouts.size()),
    .pSetLayouts = set_layouts.empty() ? nullptr : set_layouts.data(),
    .pushConstantRangeCount = desc.push_uniform_size > 0 ? 1u : 0u,
    .pPushConstantRanges = desc.push_uniform_size > 0 ? &push_range : nullptr,
  };
  VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
  VkResult res = vkCreatePipelineLayout(impl_->context_.device, &layout_ci, nullptr, &pipeline_layout);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    return {};
  }

  VkComputePipelineCreateInfo cp_ci{
    .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .stage{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .stage = VK_SHADER_STAGE_COMPUTE_BIT,
      .module = cs->module,
      .pName = desc.entry,
      .pSpecializationInfo = nullptr,
    },
    .layout = pipeline_layout,
    .basePipelineHandle = VK_NULL_HANDLE,
    .basePipelineIndex = -1,
  };
  VkPipeline pipeline = VK_NULL_HANDLE;
  res = vkCreateComputePipelines(impl_->context_.device, VK_NULL_HANDLE, 1, &cp_ci, nullptr, &pipeline);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(impl_->context_, res);
    vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
    return {};
  }

  Impl::ComputePipelineData data{};
  data.pipeline = pipeline;
  data.layout = pipeline_layout;
  data.push_uniform_size = desc.push_uniform_size;
  data.bind_group_count = static_cast<uint32_t>(desc.bind_group_layouts.size());

  const ComputePipeline handle = impl_->compute_pipelines_.allocate(std::move(data));
  if (!handle) {
    vkDestroyPipeline(impl_->context_.device, pipeline, nullptr);
    vkDestroyPipelineLayout(impl_->context_.device, pipeline_layout, nullptr);
  }
  return handle;
}

void VulkanDevice::destroy(Buffer buffer) {
  Impl::BufferData data{};
  if (!impl_->buffers_.retire(buffer, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::Buffer;
  entry.handle_raw = buffer.raw;
  entry.buffer = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(Texture texture) {
  Impl::TextureData data{};
  if (!impl_->textures_.retire(texture, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::Texture;
  entry.handle_raw = texture.raw;
  entry.texture = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(Sampler sampler) {
  Impl::SamplerData data{};
  if (!impl_->samplers_.retire(sampler, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::Sampler;
  entry.handle_raw = sampler.raw;
  entry.sampler = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(Shader shader) {
  Impl::ShaderData data{};
  if (!impl_->shaders_.retire(shader, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::Shader;
  entry.handle_raw = shader.raw;
  entry.shader = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(BindGroupLayout layout) {
  Impl::BindGroupLayoutData data{};
  if (!impl_->bind_group_layouts_.retire(layout, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::BindGroupLayout;
  entry.handle_raw = layout.raw;
  entry.bind_group_layout = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(BindGroup group) {
  Impl::BindGroupData data{};
  if (!impl_->bind_groups_.retire(group, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::BindGroup;
  entry.handle_raw = group.raw;
  entry.bind_group = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(GraphicsPipeline pipeline) {
  Impl::GraphicsPipelineData data{};
  if (!impl_->graphics_pipelines_.retire(pipeline, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::GraphicsPipeline;
  entry.handle_raw = pipeline.raw;
  entry.graphics_pipeline = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(ComputePipeline pipeline) {
  Impl::ComputePipelineData data{};
  if (!impl_->compute_pipelines_.retire(pipeline, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::ComputePipeline;
  entry.handle_raw = pipeline.raw;
  entry.compute_pipeline = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

void VulkanDevice::destroy(Readback readback) {
  Impl::ReadbackData data{};
  if (!impl_->readbacks_.retire(readback, data)) {
    return;
  }
  Impl::DeferredDestroy entry{};
  entry.kind = Impl::DeferredKind::Readback;
  entry.handle_raw = readback.raw;
  entry.readback = std::move(data);
  impl_->enqueue_destroy(std::move(entry));
}

} // namespace rhi::vulkan
