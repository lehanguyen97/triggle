#include "vk_swapchain.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <utility>

namespace rhi::vulkan {
namespace {

struct WindowState {
  uint32_t width{0};
  uint32_t height{0};
  bool hidden{false};
};

bool query_window_state(SDL_Window* window, WindowState& state) {
  int width = 0;
  int height = 0;
  if (!SDL_GetWindowSizeInPixels(window, &width, &height)) {
    return false;
  }

  const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
  state.hidden = (flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0;
  if (width <= 0 || height <= 0) {
    state.width = 0;
    state.height = 0;
  } else {
    state.width = static_cast<uint32_t>(width);
    state.height = static_cast<uint32_t>(height);
  }
  return true;
}

RErr map_result(VulkanContext& context, VkResult result) {
  if (result == VK_ERROR_DEVICE_LOST) {
    context.mark_device_lost();
  }
  return vk_result_to_r_err(result);
}

bool choose_extent(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t requested_width, uint32_t requested_height,
  VkExtent2D& extent) {
  if (capabilities.currentExtent.width != UINT32_MAX || capabilities.currentExtent.height != UINT32_MAX) {
    if (capabilities.currentExtent.width == UINT32_MAX || capabilities.currentExtent.height == UINT32_MAX) {
      return false;
    }
    extent = capabilities.currentExtent;
    return true;
  }

  if (capabilities.minImageExtent.width > capabilities.maxImageExtent.width ||
    capabilities.minImageExtent.height > capabilities.maxImageExtent.height) {
    return false;
  }
  extent.width = std::clamp(requested_width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
  extent.height = std::clamp(requested_height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
  return true;
}

bool choose_image_count(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t& image_count) {
  if (capabilities.minImageCount == 0) {
    return false;
  }

  image_count = capabilities.minImageCount;
  if (image_count < UINT32_MAX) {
    ++image_count;
  }
  if (capabilities.maxImageCount != 0 && image_count > capabilities.maxImageCount) {
    image_count = capabilities.maxImageCount;
  }
  return image_count >= capabilities.minImageCount;
}

bool choose_pre_transform(const VkSurfaceCapabilitiesKHR& capabilities, VkSurfaceTransformFlagBitsKHR& transform) {
  const auto is_supported = [&capabilities](VkSurfaceTransformFlagBitsKHR candidate) {
    return (static_cast<uint32_t>(capabilities.supportedTransforms) & static_cast<uint32_t>(candidate)) != 0;
  };

  if (is_supported(capabilities.currentTransform)) {
    transform = capabilities.currentTransform;
    return true;
  }
  constexpr std::array<VkSurfaceTransformFlagBitsKHR, 4> candidates = {
    VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
    VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR,
    VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR,
    VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR,
  };
  for (VkSurfaceTransformFlagBitsKHR candidate : candidates) {
    if (is_supported(candidate)) {
      transform = candidate;
      return true;
    }
  }
  return false;
}

bool choose_composite_alpha(const VkSurfaceCapabilitiesKHR& capabilities, VkCompositeAlphaFlagBitsKHR& alpha) {
  constexpr std::array<VkCompositeAlphaFlagBitsKHR, 4> candidates = {
    VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
    VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
    VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
    VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
  };
  for (VkCompositeAlphaFlagBitsKHR candidate : candidates) {
    if ((static_cast<uint32_t>(capabilities.supportedCompositeAlpha) & static_cast<uint32_t>(candidate)) != 0) {
      alpha = candidate;
      return true;
    }
  }
  return false;
}

RErr choose_format(VulkanContext& context, VkFormat& image_format, VkColorSpaceKHR& color_space) {
  uint32_t format_count = 0;
  VkResult result =
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical_device, context.surface, &format_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  if (format_count == 0) {
    return RErr::BadState;
  }

  std::vector<VkSurfaceFormatKHR> formats(format_count);
  result =
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical_device, context.surface, &format_count, formats.data());
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  formats.resize(format_count);

  constexpr std::array<VkFormat, 2> preferred_formats = {
    VK_FORMAT_B8G8R8A8_SRGB,
    VK_FORMAT_R8G8B8A8_SRGB,
  };
  for (VkFormat preferred_format : preferred_formats) {
    for (const VkSurfaceFormatKHR& surface_format : formats) {
      if (surface_format.format == preferred_format && surface_format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        image_format = preferred_format;
        color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        return RErr::Ok;
      }
    }
  }

  for (const VkSurfaceFormatKHR& surface_format : formats) {
    if (surface_format.format != VK_FORMAT_UNDEFINED ||
      surface_format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      continue;
    }
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context.physical_device, VK_FORMAT_R8G8B8A8_SRGB, &properties);
    if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0) {
      image_format = VK_FORMAT_R8G8B8A8_SRGB;
      color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      return RErr::Ok;
    }
  }
  return RErr::BadState;
}

RErr validate_fifo_present_mode(VulkanContext& context) {
  uint32_t mode_count = 0;
  VkResult result =
    vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical_device, context.surface, &mode_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  if (mode_count == 0) {
    return RErr::BadState;
  }

  std::vector<VkPresentModeKHR> modes(mode_count);
  result =
    vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical_device, context.surface, &mode_count, modes.data());
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  modes.resize(mode_count);

  for (VkPresentModeKHR mode : modes) {
    if (mode == VK_PRESENT_MODE_FIFO_KHR) {
      return RErr::Ok;
    }
  }
  return RErr::BadState;
}

} // namespace

void VulkanSwapchain::destroy_resources(VkDevice device, Resources& resources) {
  if (device != VK_NULL_HANDLE) {
    for (VkImageView image_view : resources.image_views) {
      if (image_view != VK_NULL_HANDLE) {
        vkDestroyImageView(device, image_view, nullptr);
      }
    }
    for (VkSemaphore semaphore : resources.render_complete_semaphores) {
      if (semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(device, semaphore, nullptr);
      }
    }
    if (resources.swapchain != VK_NULL_HANDLE) {
      vkDestroySwapchainKHR(device, resources.swapchain, nullptr);
    }
  }
  resources = {};
}

RErr VulkanSwapchain::create_resources(uint32_t width, uint32_t height, VkSwapchainKHR old_swapchain,
  Resources& resources, bool& swapchain_created, bool& should_suspend) {
  VulkanContext& context = context_;
  swapchain_created = false;
  should_suspend = false;

  VkSurfaceCapabilitiesKHR capabilities{};
  VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.physical_device, context.surface, &capabilities);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }

  if (!choose_extent(capabilities, width, height, resources.extent)) {
    return RErr::BadState;
  }
  if (resources.extent.width == 0 || resources.extent.height == 0) {
    should_suspend = true;
    return RErr::Ok;
  }
  if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
    return RErr::BadState;
  }
  VkImageUsageFlags image_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0) {
    image_usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  }

  VkColorSpaceKHR color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  RErr format_result = choose_format(context, resources.image_format, color_space);
  if (format_result != RErr::Ok) {
    return format_result;
  }

  VkSurfaceTransformFlagBitsKHR pre_transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  if (!choose_pre_transform(capabilities, pre_transform)) {
    return RErr::BadState;
  }
  VkCompositeAlphaFlagBitsKHR composite_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!choose_composite_alpha(capabilities, composite_alpha)) {
    return RErr::BadState;
  }
  uint32_t requested_image_count = 0;
  if (!choose_image_count(capabilities, requested_image_count)) {
    return RErr::BadState;
  }
  RErr present_mode_result = validate_fifo_present_mode(context);
  if (present_mode_result != RErr::Ok) {
    return present_mode_result;
  }

  if (old_swapchain != VK_NULL_HANDLE) {
    result = vkDeviceWaitIdle(context.device);
    if (result != VK_SUCCESS) {
      return map_result(context, result);
    }
  }

  VkSwapchainCreateInfoKHR swapchain_ci{
    .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
    .surface = context.surface,
    .minImageCount = requested_image_count,
    .imageFormat = resources.image_format,
    .imageColorSpace = color_space,
    .imageExtent = resources.extent,
    .imageArrayLayers = 1,
    .imageUsage = image_usage,
    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .preTransform = pre_transform,
    .compositeAlpha = composite_alpha,
    .presentMode = VK_PRESENT_MODE_FIFO_KHR,
    .clipped = VK_TRUE,
    .oldSwapchain = old_swapchain,
  };
  VkSwapchainKHR new_swapchain = VK_NULL_HANDLE;
  result = vkCreateSwapchainKHR(context.device, &swapchain_ci, nullptr, &new_swapchain);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  resources.swapchain = new_swapchain;
  swapchain_created = true;

  uint32_t image_count = 0;
  result = vkGetSwapchainImagesKHR(context.device, resources.swapchain, &image_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  if (image_count == 0) {
    return RErr::BadState;
  }
  resources.images.resize(image_count);
  result = vkGetSwapchainImagesKHR(context.device, resources.swapchain, &image_count, resources.images.data());
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  resources.images.resize(image_count);

  resources.image_views.resize(image_count);
  for (uint32_t index = 0; index < image_count; ++index) {
    VkImageViewCreateInfo view_ci{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = resources.images[index],
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = resources.image_format,
      .subresourceRange{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .levelCount = 1,
        .layerCount = 1,
      },
    };
    result = vkCreateImageView(context.device, &view_ci, nullptr, &resources.image_views[index]);
    if (result != VK_SUCCESS) {
      return map_result(context, result);
    }
  }

  VkSemaphoreCreateInfo semaphore_ci{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
  };
  resources.render_complete_semaphores.resize(image_count);
  for (VkSemaphore& semaphore : resources.render_complete_semaphores) {
    result = vkCreateSemaphore(context.device, &semaphore_ci, nullptr, &semaphore);
    if (result != VK_SUCCESS) {
      return map_result(context, result);
    }
  }
  return RErr::Ok;
}

VulkanSwapchain::VulkanSwapchain(VulkanContext& context) : context_(context) {}

VulkanSwapchain::~VulkanSwapchain() {
  shutdown();
}

RErr VulkanSwapchain::create() {
  if (context_.is_lost()) {
    return RErr::DeviceLost;
  }
  if (!context_.is_initialized() || context_.window == nullptr) {
    return RErr::BadState;
  }

  WindowState state;
  if (!query_window_state(context_.window, state)) {
    return RErr::BadState;
  }
  return resize(state.width, state.height);
}

RErr VulkanSwapchain::resize(uint32_t width, uint32_t height) {
  if (context_.is_lost()) {
    return RErr::DeviceLost;
  }
  if (!context_.is_initialized() || context_.device == VK_NULL_HANDLE || context_.physical_device == VK_NULL_HANDLE ||
    context_.surface == VK_NULL_HANDLE || context_.window == nullptr) {
    return RErr::BadState;
  }

  WindowState state;
  if (!query_window_state(context_.window, state)) {
    return RErr::BadState;
  }
  if (state.hidden || state.width == 0 || state.height == 0 || width == 0 || height == 0) {
    suspend();
    return RErr::Ok;
  }
  Resources replacement;
  bool swapchain_created = false;
  bool should_suspend = false;
  RErr result = create_resources(width, height, resources_.swapchain, replacement, swapchain_created, should_suspend);
  if (should_suspend) {
    suspend();
    return RErr::Ok;
  }
  if (result != RErr::Ok) {
    if (swapchain_created) {
      destroy_resources(context_.device, resources_);
      resources_ = std::move(replacement);
      replacement = {};
      suspend();
    }
    return result;
  }

  destroy_resources(context_.device, resources_);
  resources_ = std::move(replacement);
  replacement = {};
  current_image_index_ = INVALID_IMAGE_INDEX;
  suspended_ = false;
  return RErr::Ok;
}

SwapchainAcquireResult VulkanSwapchain::acquire(VkSemaphore image_acquired_semaphore) {
  current_image_index_ = INVALID_IMAGE_INDEX;
  if (context_.is_lost()) {
    return SwapchainAcquireResult::Fatal;
  }
  if (!context_.is_initialized() || context_.device == VK_NULL_HANDLE || context_.surface == VK_NULL_HANDLE ||
    context_.window == nullptr || image_acquired_semaphore == VK_NULL_HANDLE) {
    return SwapchainAcquireResult::Fatal;
  }

  WindowState state;
  if (!query_window_state(context_.window, state)) {
    return SwapchainAcquireResult::Fatal;
  }
  if (state.hidden || state.width == 0 || state.height == 0) {
    suspend();
    return SwapchainAcquireResult::Suspended;
  }
  if (suspended_ || resources_.swapchain == VK_NULL_HANDLE) {
    return SwapchainAcquireResult::OutOfDate;
  }

  uint32_t image_index = 0;
  VkResult result = vkAcquireNextImageKHR(context_.device, resources_.swapchain, UINT64_MAX, image_acquired_semaphore,
    VK_NULL_HANDLE, &image_index);
  if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
    if (image_index >= resources_.images.size() || image_index >= resources_.image_views.size() ||
      image_index >= resources_.render_complete_semaphores.size() || resources_.images[image_index] == VK_NULL_HANDLE ||
      resources_.image_views[image_index] == VK_NULL_HANDLE ||
      resources_.render_complete_semaphores[image_index] == VK_NULL_HANDLE) {
      return SwapchainAcquireResult::Fatal;
    }
    current_image_index_ = image_index;
#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
    if (result == VK_SUBOPTIMAL_KHR) {
      SDL_Log("RHI acquire suboptimal");
    }
#endif
    return result == VK_SUCCESS ? SwapchainAcquireResult::Success : SwapchainAcquireResult::Suboptimal;
  }
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
    SDL_Log("RHI acquire out-of-date");
#endif
    return SwapchainAcquireResult::OutOfDate;
  }
  if (result == VK_ERROR_DEVICE_LOST) {
    context_.mark_device_lost();
  }
  return SwapchainAcquireResult::Fatal;
}

void VulkanSwapchain::shutdown() noexcept {
  destroy_resources(context_.device, resources_);
  current_image_index_ = INVALID_IMAGE_INDEX;
  suspended_ = false;
}

void VulkanSwapchain::suspend() noexcept {
  current_image_index_ = INVALID_IMAGE_INDEX;
  suspended_ = true;
}

bool VulkanSwapchain::has_current_image() const {
  return !suspended_ && resources_.swapchain != VK_NULL_HANDLE && current_image_index_ < resources_.images.size() &&
    current_image_index_ < resources_.image_views.size() &&
    current_image_index_ < resources_.render_complete_semaphores.size() &&
    resources_.images[current_image_index_] != VK_NULL_HANDLE &&
    resources_.image_views[current_image_index_] != VK_NULL_HANDLE &&
    resources_.render_complete_semaphores[current_image_index_] != VK_NULL_HANDLE;
}

VkImage VulkanSwapchain::current_image() const {
  return has_current_image() ? resources_.images[current_image_index_] : VK_NULL_HANDLE;
}

VkImageView VulkanSwapchain::current_image_view() const {
  return has_current_image() ? resources_.image_views[current_image_index_] : VK_NULL_HANDLE;
}

VkSemaphore VulkanSwapchain::current_render_complete_semaphore() const {
  return has_current_image() ? resources_.render_complete_semaphores[current_image_index_] : VK_NULL_HANDLE;
}

} // namespace rhi::vulkan
