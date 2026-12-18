#pragma once

#include "vk_common.h"

#include <cstdint>
#include <string>

namespace rhi::vulkan {

// Owns the Vulkan instance, physical/logical device, queue, and VMA allocator.
// Surfaces are decoupled and owned per Surface handle.
class VulkanContext {
public:
  VulkanContext() = default;
  ~VulkanContext();

  VulkanContext(const VulkanContext&) = delete;
  VulkanContext& operator=(const VulkanContext&) = delete;
  VulkanContext(VulkanContext&&) = delete;
  VulkanContext& operator=(VulkanContext&&) = delete;

  Error init(const DeviceDesc& desc, std::string& error_message);
  void shutdown() noexcept;

  bool is_initialized() const {
    return initialized_;
  }
  bool is_lost() const {
    return lost_;
  }
  void mark_device_lost() noexcept {
    lost_ = true;
  }

  VkInstance instance{VK_NULL_HANDLE};
  VkPhysicalDevice physical_device{VK_NULL_HANDLE};
  VkDevice device{VK_NULL_HANDLE};
  VkQueue queue{VK_NULL_HANDLE};
  uint32_t queue_family{0};
  VmaAllocator allocator{VK_NULL_HANDLE};

  bool surface_extensions_enabled{false};
  bool swapchain_extension_enabled{false};
  bool anisotropy_enabled{false};
  bool fill_mode_non_solid_enabled{false};
  float max_sampler_anisotropy{1.0f};

private:
  VkDebugUtilsMessengerEXT debug_messenger_{VK_NULL_HANDLE};
  bool volk_initialized_{false};
  bool lost_{false};
  bool initialized_{false};
};

} // namespace rhi::vulkan
