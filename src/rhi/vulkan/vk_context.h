#pragma once

#include "vk_common.h"

#include <cstdint>

struct SDL_Window;

namespace rhi::vulkan {

// Owns the Vulkan instance, surface, device, queue, and VMA allocator. The SDL
// window and Vulkan loader remain owned by the platform layer.
class VulkanContext {
public:
  VulkanContext() = default;
  ~VulkanContext();

  VulkanContext(const VulkanContext&) = delete;
  VulkanContext& operator=(const VulkanContext&) = delete;
  VulkanContext(VulkanContext&&) = delete;
  VulkanContext& operator=(VulkanContext&&) = delete;

  RErr init(SDL_Window* sdl_window);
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
  VkSurfaceKHR surface{VK_NULL_HANDLE};
  VmaAllocator allocator{VK_NULL_HANDLE};
  SDL_Window* window{nullptr};

private:
  VkDebugUtilsMessengerEXT debug_messenger_{VK_NULL_HANDLE};
  bool volk_initialized_{false};
  bool lost_{false};
  bool initialized_{false};
};

} // namespace rhi::vulkan
