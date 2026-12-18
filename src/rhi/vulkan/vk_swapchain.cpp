#include "vk_swapchain.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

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

Error map_result(VulkanContext& context, VkResult result) {
  if (result == VK_ERROR_DEVICE_LOST) {
    context.mark_device_lost();
  }
  return vk_result_to_error(result);
}

Format vk_format_to_rhi(VkFormat format) {
  switch (format) {
  case VK_FORMAT_B8G8R8A8_SRGB:
    return Format::BGRA8_SRGB;
  case VK_FORMAT_R8G8B8A8_SRGB:
    return Format::RGBA8_SRGB;
  case VK_FORMAT_B8G8R8A8_UNORM:
    return Format::BGRA8_UNORM;
  case VK_FORMAT_R8G8B8A8_UNORM:
    return Format::RGBA8_UNORM;
  default:
    return Format::Undefined;
  }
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

Error choose_format(VulkanContext& context, VkSurfaceKHR surface, VkFormat& image_format,
  VkColorSpaceKHR& color_space) {
  uint32_t format_count = 0;
  VkResult result = vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical_device, surface, &format_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  if (format_count == 0) {
    return Error::Unsupported;
  }

  std::vector<VkSurfaceFormatKHR> formats(format_count);
  result = vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical_device, surface, &format_count, formats.data());
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  formats.resize(format_count);

  constexpr std::array<VkFormat, 4> preferred_formats = {
    VK_FORMAT_B8G8R8A8_SRGB,
    VK_FORMAT_R8G8B8A8_SRGB,
    VK_FORMAT_B8G8R8A8_UNORM,
    VK_FORMAT_R8G8B8A8_UNORM,
  };
  for (VkFormat preferred : preferred_formats) {
    for (const VkSurfaceFormatKHR& surface_format : formats) {
      if (surface_format.format == preferred && surface_format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        image_format = preferred;
        color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        return Error::Ok;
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
      return Error::Ok;
    }
  }
  return Error::Unsupported;
}

Error validate_fifo_present_mode(VulkanContext& context, VkSurfaceKHR surface) {
  uint32_t mode_count = 0;
  VkResult result = vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical_device, surface, &mode_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  if (mode_count == 0) {
    return Error::Unsupported;
  }

  std::vector<VkPresentModeKHR> modes(mode_count);
  result = vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical_device, surface, &mode_count, modes.data());
  if (result != VK_SUCCESS) {
    return map_result(context, result);
  }
  modes.resize(mode_count);

  for (VkPresentModeKHR mode : modes) {
    if (mode == VK_PRESENT_MODE_FIFO_KHR) {
      return Error::Ok;
    }
  }
  return Error::Unsupported;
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

Error VulkanSwapchain::create_resources(uint32_t width, uint32_t height, VkSwapchainKHR old_swapchain,
  Resources& resources, bool& swapchain_created, bool& should_suspend) {
  swapchain_created = false;
  should_suspend = false;

  VkSurfaceCapabilitiesKHR capabilities{};
  VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.physical_device, surface_, &capabilities);
  if (result != VK_SUCCESS) {
    return map_result(context_, result);
  }

  if (!choose_extent(capabilities, width, height, resources.extent)) {
    return Error::BadState;
  }
  if (resources.extent.width == 0 || resources.extent.height == 0) {
    should_suspend = true;
    return Error::Ok;
  }
  if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
    return Error::Unsupported;
  }

  VkImageUsageFlags image_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  supports_transfer_src_ = false;
  if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0) {
    VkFormatProperties fmt_props{};
    vkGetPhysicalDeviceFormatProperties(context_.physical_device, preferred_vk_format_, &fmt_props);
    if ((fmt_props.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) != 0) {
      image_usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
      supports_transfer_src_ = true;
    }
  }

  resources.image_format = preferred_vk_format_;

  VkSurfaceTransformFlagBitsKHR pre_transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  if (!choose_pre_transform(capabilities, pre_transform)) {
    return Error::BadState;
  }
  VkCompositeAlphaFlagBitsKHR composite_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!choose_composite_alpha(capabilities, composite_alpha)) {
    return Error::BadState;
  }
  uint32_t requested_image_count = 0;
  if (!choose_image_count(capabilities, requested_image_count)) {
    return Error::BadState;
  }
  const Error present_mode_result = validate_fifo_present_mode(context_, surface_);
  if (present_mode_result != Error::Ok) {
    return present_mode_result;
  }

  if (old_swapchain != VK_NULL_HANDLE) {
    result = vkDeviceWaitIdle(context_.device);
    if (result != VK_SUCCESS) {
      return map_result(context_, result);
    }
  }

  VkSwapchainCreateInfoKHR swapchain_ci{
    .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
    .pNext = nullptr,
    .flags = 0,
    .surface = surface_,
    .minImageCount = requested_image_count,
    .imageFormat = resources.image_format,
    .imageColorSpace = preferred_color_space_,
    .imageExtent = resources.extent,
    .imageArrayLayers = 1,
    .imageUsage = image_usage,
    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
    .preTransform = pre_transform,
    .compositeAlpha = composite_alpha,
    .presentMode = VK_PRESENT_MODE_FIFO_KHR,
    .clipped = VK_TRUE,
    .oldSwapchain = old_swapchain,
  };
  VkSwapchainKHR new_swapchain = VK_NULL_HANDLE;
  result = vkCreateSwapchainKHR(context_.device, &swapchain_ci, nullptr, &new_swapchain);
  if (result != VK_SUCCESS) {
    return map_result(context_, result);
  }
  resources.swapchain = new_swapchain;
  swapchain_created = true;

  uint32_t image_count = 0;
  result = vkGetSwapchainImagesKHR(context_.device, resources.swapchain, &image_count, nullptr);
  if (result != VK_SUCCESS) {
    return map_result(context_, result);
  }
  if (image_count == 0) {
    return Error::BadState;
  }
  resources.images.resize(image_count);
  result = vkGetSwapchainImagesKHR(context_.device, resources.swapchain, &image_count, resources.images.data());
  if (result != VK_SUCCESS) {
    return map_result(context_, result);
  }
  resources.images.resize(image_count);

  resources.image_views.resize(image_count);
  for (uint32_t index = 0; index < image_count; ++index) {
    VkImageViewCreateInfo view_ci{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .image = resources.images[index],
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = resources.image_format,
      .components{},
      .subresourceRange{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
      },
    };
    result = vkCreateImageView(context_.device, &view_ci, nullptr, &resources.image_views[index]);
    if (result != VK_SUCCESS) {
      return map_result(context_, result);
    }
  }

  VkSemaphoreCreateInfo semaphore_ci{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
  };
  resources.render_complete_semaphores.resize(image_count);
  for (VkSemaphore& semaphore : resources.render_complete_semaphores) {
    result = vkCreateSemaphore(context_.device, &semaphore_ci, nullptr, &semaphore);
    if (result != VK_SUCCESS) {
      return map_result(context_, result);
    }
  }
  return Error::Ok;
}

VulkanSwapchain::VulkanSwapchain(VulkanContext& context) : context_(context) {}

VulkanSwapchain::~VulkanSwapchain() {
  shutdown();
}

Error VulkanSwapchain::init(SDL_Window* sdl_window) {
  if (context_.is_lost()) {
    return Error::DeviceLost;
  }
  if (!context_.is_initialized() || !context_.surface_extensions_enabled || !context_.swapchain_extension_enabled ||
    sdl_window == nullptr || surface_ != VK_NULL_HANDLE) {
    return Error::BadState;
  }

  VkSurfaceKHR new_surface = VK_NULL_HANDLE;
  if (!SDL_Vulkan_CreateSurface(sdl_window, context_.instance, nullptr, &new_surface)) {
    return Error::BadState;
  }

  VkBool32 present_supported = VK_FALSE;
  const VkResult support_result = vkGetPhysicalDeviceSurfaceSupportKHR(context_.physical_device, context_.queue_family,
    new_surface, &present_supported);
  if (support_result != VK_SUCCESS || present_supported != VK_TRUE) {
    SDL_Vulkan_DestroySurface(context_.instance, new_surface, nullptr);
    return support_result != VK_SUCCESS ? map_result(context_, support_result) : Error::Unsupported;
  }

  VkFormat format = VK_FORMAT_UNDEFINED;
  VkColorSpaceKHR color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  const Error format_err = choose_format(context_, new_surface, format, color_space);
  if (format_err != Error::Ok) {
    SDL_Vulkan_DestroySurface(context_.instance, new_surface, nullptr);
    return format_err;
  }

  const Format rhi_fmt = vk_format_to_rhi(format);
  if (rhi_fmt == Format::Undefined) {
    SDL_Vulkan_DestroySurface(context_.instance, new_surface, nullptr);
    return Error::Unsupported;
  }

  window_ = sdl_window;
  surface_ = new_surface;
  preferred_vk_format_ = format;
  preferred_color_space_ = color_space;
  preferred_rhi_format_ = rhi_fmt;

  WindowState state;
  if (!query_window_state(window_, state)) {
    shutdown();
    return Error::BadState;
  }

  const Error resize_err = resize(state.width, state.height);
  if (resize_err != Error::Ok) {
    shutdown();
    return resize_err;
  }
  return Error::Ok;
}

Error VulkanSwapchain::resize(uint32_t width, uint32_t height) {
  if (context_.is_lost()) {
    return Error::DeviceLost;
  }
  if (!context_.is_initialized() || context_.device == VK_NULL_HANDLE || context_.physical_device == VK_NULL_HANDLE ||
    surface_ == VK_NULL_HANDLE || window_ == nullptr) {
    return Error::BadState;
  }

  WindowState state;
  if (!query_window_state(window_, state)) {
    return Error::BadState;
  }
  if (state.hidden || state.width == 0 || state.height == 0 || width == 0 || height == 0) {
    suspend();
    recreate_pending_ = false;
    return Error::Ok;
  }

  Resources replacement;
  bool swapchain_created = false;
  bool should_suspend = false;
  const Error result =
    create_resources(width, height, resources_.swapchain, replacement, swapchain_created, should_suspend);
  if (should_suspend) {
    suspend();
    recreate_pending_ = false;
    return Error::Ok;
  }
  if (result != Error::Ok) {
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
  recreate_pending_ = false;
  return Error::Ok;
}

SwapchainAcquireResult VulkanSwapchain::acquire(VkSemaphore image_acquired_semaphore) {
  current_image_index_ = INVALID_IMAGE_INDEX;
  if (context_.is_lost()) {
    return SwapchainAcquireResult::Fatal;
  }
  if (!context_.is_initialized() || context_.device == VK_NULL_HANDLE || surface_ == VK_NULL_HANDLE ||
    window_ == nullptr || image_acquired_semaphore == VK_NULL_HANDLE) {
    return SwapchainAcquireResult::Fatal;
  }

  WindowState state;
  if (!query_window_state(window_, state)) {
    return SwapchainAcquireResult::Fatal;
  }
  if (state.hidden || state.width == 0 || state.height == 0) {
    suspend();
    return SwapchainAcquireResult::Suspended;
  }
  if (suspended_ || recreate_pending_ || resources_.swapchain == VK_NULL_HANDLE) {
    return SwapchainAcquireResult::OutOfDate;
  }

  uint32_t image_index = 0;
  const VkResult result = vkAcquireNextImageKHR(context_.device, resources_.swapchain, UINT64_MAX,
    image_acquired_semaphore, VK_NULL_HANDLE, &image_index);
  if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
    if (image_index >= resources_.images.size() || image_index >= resources_.image_views.size() ||
      image_index >= resources_.render_complete_semaphores.size() ||
      resources_.images[image_index] == VK_NULL_HANDLE || resources_.image_views[image_index] == VK_NULL_HANDLE ||
      resources_.render_complete_semaphores[image_index] == VK_NULL_HANDLE) {
      return SwapchainAcquireResult::Fatal;
    }
    current_image_index_ = image_index;
    if (result == VK_SUBOPTIMAL_KHR) {
      recreate_pending_ = true;
      return SwapchainAcquireResult::Suboptimal;
    }
    return SwapchainAcquireResult::Success;
  }
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    recreate_pending_ = true;
    return SwapchainAcquireResult::OutOfDate;
  }
  if (result == VK_ERROR_DEVICE_LOST) {
    context_.mark_device_lost();
  }
  return SwapchainAcquireResult::Fatal;
}

void VulkanSwapchain::shutdown() noexcept {
  destroy_resources(context_.device, resources_);
  if (surface_ != VK_NULL_HANDLE && context_.instance != VK_NULL_HANDLE) {
    SDL_Vulkan_DestroySurface(context_.instance, surface_, nullptr);
    surface_ = VK_NULL_HANDLE;
  }
  window_ = nullptr;
  preferred_vk_format_ = VK_FORMAT_UNDEFINED;
  preferred_rhi_format_ = Format::Undefined;
  supports_transfer_src_ = false;
  current_image_index_ = INVALID_IMAGE_INDEX;
  suspended_ = false;
  recreate_pending_ = false;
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
