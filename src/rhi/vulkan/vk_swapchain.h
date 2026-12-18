#pragma once

#include "vk_context.h"

#include <cstdint>
#include <limits>
#include <vector>

struct SDL_Window;

namespace rhi::vulkan {

enum class SwapchainAcquireResult {
  Success,
  Suboptimal,
  OutOfDate,
  Suspended,
  Fatal,
};

// Owns a VkSurfaceKHR and its color-only swapchain resources.
class VulkanSwapchain {
public:
  explicit VulkanSwapchain(VulkanContext& context);
  ~VulkanSwapchain();

  VulkanSwapchain(const VulkanSwapchain&) = delete;
  VulkanSwapchain& operator=(const VulkanSwapchain&) = delete;
  VulkanSwapchain(VulkanSwapchain&&) = delete;
  VulkanSwapchain& operator=(VulkanSwapchain&&) = delete;

  Error init(SDL_Window* window);
  Error resize(uint32_t width, uint32_t height);
  SwapchainAcquireResult acquire(VkSemaphore image_acquired_semaphore);

  // Caller must ensure GPU work using these resources has completed.
  void shutdown() noexcept;

  bool is_suspended() const {
    return suspended_;
  }
  bool recreate_pending() const {
    return recreate_pending_;
  }
  void mark_recreate_pending() {
    recreate_pending_ = true;
  }
  bool supports_transfer_src() const {
    return supports_transfer_src_;
  }

  bool has_current_image() const;
  VkSurfaceKHR surface_handle() const {
    return surface_;
  }
  VkSwapchainKHR handle() const {
    return resources_.swapchain;
  }
  VkFormat vk_format() const {
    return preferred_vk_format_;
  }
  Format rhi_format() const {
    return preferred_rhi_format_;
  }
  VkExtent2D extent() const {
    return resources_.extent;
  }
  uint32_t image_count() const {
    return static_cast<uint32_t>(resources_.images.size());
  }
  uint32_t current_image_index() const {
    return current_image_index_;
  }
  VkImage current_image() const;
  VkImageView current_image_view() const;
  VkSemaphore current_render_complete_semaphore() const;

private:
  static constexpr uint32_t INVALID_IMAGE_INDEX = std::numeric_limits<uint32_t>::max();

  struct Resources {
    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    VkFormat image_format{VK_FORMAT_UNDEFINED};
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkImageView> image_views;
    std::vector<VkSemaphore> render_complete_semaphores;
  };

  static void destroy_resources(VkDevice device, Resources& resources);
  Error create_resources(uint32_t width, uint32_t height, VkSwapchainKHR old_swapchain, Resources& resources,
    bool& swapchain_created, bool& should_suspend);
  void suspend() noexcept;

  VulkanContext& context_;
  SDL_Window* window_{nullptr};
  VkSurfaceKHR surface_{VK_NULL_HANDLE};
  VkFormat preferred_vk_format_{VK_FORMAT_UNDEFINED};
  VkColorSpaceKHR preferred_color_space_{VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
  Format preferred_rhi_format_{Format::Undefined};
  bool supports_transfer_src_{false};
  Resources resources_{};
  uint32_t current_image_index_{INVALID_IMAGE_INDEX};
  bool suspended_{false};
  bool recreate_pending_{false};
};

} // namespace rhi::vulkan
