#include "vk_device_impl.h"

#include "vk_translate.h"

#include <limits>
#include <memory>
#include <string>
#include <utility>

namespace rhi::vulkan {

VulkanDevice::Impl::Impl() : command_buffer_(*this), copy_pass_(*this), render_pass_(*this), compute_pass_(*this) {}

VulkanDevice::Impl::~Impl() {
  shutdown();
}

Error VulkanDevice::Impl::init(const DeviceDesc& desc, std::string& error_message) {
  const Error ctx_err = context_.init(desc, error_message);
  if (ctx_err != Error::Ok) {
    return ctx_err;
  }
  VkDescriptorPool initial_pool = VK_NULL_HANDLE;
  if (!create_descriptor_pool(initial_pool)) {
    error_message = "Failed to create initial Vulkan descriptor pool";
    shutdown();
    return Error::OutOfMemory;
  }
  return Error::Ok;
}

VulkanDevice::Impl::CommandSlot* VulkanDevice::Impl::allocate_command_slot() {
  auto slot = std::make_unique<CommandSlot>();
  VkCommandPoolCreateInfo pool_ci{
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
    .queueFamilyIndex = context_.queue_family,
  };
  if (vkCreateCommandPool(context_.device, &pool_ci, nullptr, &slot->pool) != VK_SUCCESS) {
    return nullptr;
  }
  VkCommandBufferAllocateInfo alloc_ci{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
    .pNext = nullptr,
    .commandPool = slot->pool,
    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
    .commandBufferCount = 1,
  };
  if (vkAllocateCommandBuffers(context_.device, &alloc_ci, &slot->buffer) != VK_SUCCESS) {
    vkDestroyCommandPool(context_.device, slot->pool, nullptr);
    return nullptr;
  }
  VkFenceCreateInfo fence_ci{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_FENCE_CREATE_SIGNALED_BIT,
  };
  if (vkCreateFence(context_.device, &fence_ci, nullptr, &slot->fence) != VK_SUCCESS) {
    vkDestroyCommandPool(context_.device, slot->pool, nullptr);
    return nullptr;
  }
  VkSemaphoreCreateInfo sem_ci{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
  };
  if (vkCreateSemaphore(context_.device, &sem_ci, nullptr, &slot->acquire_semaphore) != VK_SUCCESS) {
    vkDestroyFence(context_.device, slot->fence, nullptr);
    vkDestroyCommandPool(context_.device, slot->pool, nullptr);
    return nullptr;
  }
  CommandSlot* ptr = slot.get();
  command_slots_.push_back(std::move(slot));
  return ptr;
}

bool VulkanDevice::Impl::recreate_acquire_semaphore(CommandSlot& slot) {
  if (!slot.acquire_semaphore_dirty) {
    return true;
  }
  if (slot.acquire_semaphore != VK_NULL_HANDLE) {
    vkDestroySemaphore(context_.device, slot.acquire_semaphore, nullptr);
    slot.acquire_semaphore = VK_NULL_HANDLE;
  }
  VkSemaphoreCreateInfo sem_ci{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
  };
  const VkResult res = vkCreateSemaphore(context_.device, &sem_ci, nullptr, &slot.acquire_semaphore);
  if (res != VK_SUCCESS) {
    (void)map_vk_result(context_, res);
    return false;
  }
  slot.acquire_semaphore_dirty = false;
  return true;
}

void VulkanDevice::Impl::release_stagings(CommandSlot& slot) {
  for (const StagingAllocation& s : slot.stagings) {
    if (s.buffer != VK_NULL_HANDLE && s.allocation != VK_NULL_HANDLE && context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, s.buffer, s.allocation);
    }
  }
  slot.stagings.clear();
}

void VulkanDevice::Impl::poll_submissions() {
  if (context_.device == VK_NULL_HANDLE || context_.is_lost()) {
    return;
  }
  uint64_t lowest_pending = std::numeric_limits<uint64_t>::max();
  for (std::unique_ptr<CommandSlot>& slot : command_slots_) {
    if (!slot->in_flight) {
      continue;
    }
    const VkResult status = vkGetFenceStatus(context_.device, slot->fence);
    if (status == VK_SUCCESS) {
      release_stagings(*slot);
      slot->acquired_swapchains.clear();
      slot->pending_readbacks.clear();
      slot->in_flight = false;
    } else if (status == VK_NOT_READY) {
      if (slot->submit_serial < lowest_pending) {
        lowest_pending = slot->submit_serial;
      }
    } else {
      (void)map_vk_result(context_, status);
    }
  }
  if (lowest_pending == std::numeric_limits<uint64_t>::max()) {
    completed_serial_ = last_submitted_serial_;
  } else if (lowest_pending > 0 && lowest_pending - 1 > completed_serial_) {
    completed_serial_ = lowest_pending - 1;
  }
}

void VulkanDevice::Impl::tick() {
  poll_submissions();
  flush_deferred_destroys();
}

void VulkanDevice::Impl::shutdown() {
  if (shutdown_done_) {
    return;
  }
  shutdown_done_ = true;

  if (context_.device != VK_NULL_HANDLE && !context_.is_lost()) {
    const VkResult res = vkDeviceWaitIdle(context_.device);
    if (res == VK_ERROR_DEVICE_LOST) {
      context_.mark_device_lost();
    }
  }

  for (DeferredDestroy& entry : deferred_destroys_) {
    destroy_deferred_entry(entry);
  }
  deferred_destroys_.clear();

  readbacks_.drain_all([this](Readback, ReadbackData& rb) {
    if (rb.buffer != VK_NULL_HANDLE && rb.allocation != VK_NULL_HANDLE && context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, rb.buffer, rb.allocation);
    }
  });
  bind_groups_.drain_all([this](BindGroup, BindGroupData& bg) {
    if (bg.set != VK_NULL_HANDLE && bg.pool != VK_NULL_HANDLE && context_.device != VK_NULL_HANDLE) {
      (void)vkFreeDescriptorSets(context_.device, bg.pool, 1, &bg.set);
    }
  });
  graphics_pipelines_.drain_all([this](GraphicsPipeline, GraphicsPipelineData& gp) {
    if (context_.device != VK_NULL_HANDLE) {
      if (gp.pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(context_.device, gp.pipeline, nullptr);
      }
      if (gp.layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(context_.device, gp.layout, nullptr);
      }
    }
  });
  compute_pipelines_.drain_all([this](ComputePipeline, ComputePipelineData& cp) {
    if (context_.device != VK_NULL_HANDLE) {
      if (cp.pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(context_.device, cp.pipeline, nullptr);
      }
      if (cp.layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(context_.device, cp.layout, nullptr);
      }
    }
  });
  bind_group_layouts_.drain_all([this](BindGroupLayout, BindGroupLayoutData& bgl) {
    if (bgl.layout != VK_NULL_HANDLE && context_.device != VK_NULL_HANDLE) {
      vkDestroyDescriptorSetLayout(context_.device, bgl.layout, nullptr);
    }
  });
  shaders_.drain_all([this](Shader, ShaderData& sh) {
    if (sh.module != VK_NULL_HANDLE && context_.device != VK_NULL_HANDLE) {
      vkDestroyShaderModule(context_.device, sh.module, nullptr);
    }
  });
  samplers_.drain_all([this](Sampler, SamplerData& sm) {
    if (sm.sampler != VK_NULL_HANDLE && context_.device != VK_NULL_HANDLE) {
      vkDestroySampler(context_.device, sm.sampler, nullptr);
    }
  });
  textures_.drain_all([this](Texture, TextureData& tx) {
    if (tx.view != VK_NULL_HANDLE && context_.device != VK_NULL_HANDLE) {
      vkDestroyImageView(context_.device, tx.view, nullptr);
    }
    if (tx.image != VK_NULL_HANDLE && tx.allocation != VK_NULL_HANDLE && context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyImage(context_.allocator, tx.image, tx.allocation);
    }
  });
  buffers_.drain_all([this](Buffer, BufferData& buf) {
    if (buf.buffer != VK_NULL_HANDLE && buf.allocation != VK_NULL_HANDLE && context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, buf.buffer, buf.allocation);
    }
  });
  surfaces_.drain_all([](Surface, SurfaceData& surf) {
    if (surf.swapchain) {
      surf.swapchain->shutdown();
      surf.swapchain.reset();
    }
  });
  fences_.drain_all([](Fence, FenceData&) {});

  for (std::unique_ptr<CommandSlot>& slot : command_slots_) {
    release_stagings(*slot);
    if (context_.device != VK_NULL_HANDLE) {
      if (slot->pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(context_.device, slot->pool, nullptr);
      }
      if (slot->fence != VK_NULL_HANDLE) {
        vkDestroyFence(context_.device, slot->fence, nullptr);
      }
      if (slot->acquire_semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(context_.device, slot->acquire_semaphore, nullptr);
      }
    }
  }
  command_slots_.clear();
  active_slot_ = nullptr;

  if (context_.device != VK_NULL_HANDLE) {
    for (VkDescriptorPool pool : descriptor_pools_) {
      if (pool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(context_.device, pool, nullptr);
      }
    }
  }
  descriptor_pools_.clear();

  context_.shutdown();
}

std::unique_ptr<VulkanDevice> VulkanDevice::create(const DeviceDesc& desc, Error& error_out, std::string& message_out) {
  auto impl = std::make_unique<Impl>();
  error_out = impl->init(desc, message_out);
  if (error_out != Error::Ok) {
    return nullptr;
  }
  return std::unique_ptr<VulkanDevice>(new VulkanDevice(std::move(impl)));
}

VulkanDevice::VulkanDevice(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

VulkanDevice::~VulkanDevice() = default;

Backend VulkanDevice::backend() const {
  return Backend::Vulkan;
}

void VulkanDevice::tick() {
  impl_->tick();
}

} // namespace rhi::vulkan

namespace rhi {

struct Bootstrap {};

Bootstrap* create_device_async(const DeviceDesc& desc, DeviceReadyFn on_ready, DeviceErrorFn on_error) {
  Error err = Error::Ok;
  std::string message;
  std::unique_ptr<Device> dev = vulkan::VulkanDevice::create(desc, err, message);
  if (dev) {
    if (on_ready) {
      on_ready(std::move(dev));
    }
  } else {
    if (on_error) {
      on_error(err, message);
    }
  }
  // Already settled synchronously; return null so callers never leak a bootstrap token.
  return nullptr;
}

void poll_bootstrap(Bootstrap*) {}

void destroy_bootstrap(Bootstrap* bootstrap) {
  delete bootstrap;
}

} // namespace rhi
