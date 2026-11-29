#pragma once

#include "vk_context.h"

#include <cstdint>
#include <limits>
#include <vector>

namespace rhi::vulkan {

enum class SwapchainAcquireResult {
  Success,
  Suboptimal,
  OutOfDate,
  Suspended,
  Fatal,
};

// Owns color-only swapchain resources. Acquire receives the frame's
// image-acquired semaphore; render-complete semaphores are owned here per image.
class VulkanSwapchain {
public:
  explicit VulkanSwapchain(VulkanContext& context);
  ~VulkanSwapchain();

  VulkanSwapchain(const VulkanSwapchain&) = delete;
  VulkanSwapchain& operator=(const VulkanSwapchain&) = delete;
  VulkanSwapchain(VulkanSwapchain&&) = delete;
  VulkanSwapchain& operator=(VulkanSwapchain&&) = delete;

  RErr create();
  RErr resize(uint32_t width, uint32_t height);
  SwapchainAcquireResult acquire(VkSemaphore image_acquired_semaphore);

  // The caller must ensure GPU work using these resources has completed.
  void shutdown() noexcept;

  bool is_suspended() const {
    return suspended_;
  }

  bool has_current_image() const;
  VkSwapchainKHR handle() const {
    return resources_.swapchain;
  }
  VkFormat format() const {
    return resources_.image_format;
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

  const std::vector<VkImage>& images() const {
    return resources_.images;
  }
  const std::vector<VkImageView>& image_views() const {
    return resources_.image_views;
  }
  const std::vector<VkSemaphore>& render_complete_semaphores() const {
    return resources_.render_complete_semaphores;
  }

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
  RErr create_resources(uint32_t width, uint32_t height, VkSwapchainKHR old_swapchain, Resources& resources,
    bool& swapchain_created, bool& should_suspend);
  void suspend() noexcept;

  VulkanContext& context_;
  Resources resources_{};
  uint32_t current_image_index_{INVALID_IMAGE_INDEX};
  bool suspended_{false};
};

} // namespace rhi::vulkan
