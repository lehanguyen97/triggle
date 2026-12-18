#pragma once

#include "rhi/rhi.h"

#include <cstdint>

#include <volk/volk.h>

// VMA integrates with Volk, so Volk must be included first.
#include <vma/vk_mem_alloc.h>

namespace rhi::vulkan {

inline constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

template <typename E> [[nodiscard]] constexpr bool has_flag(E value, E flag) {
  return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
}

[[nodiscard]] inline Error vk_result_to_error(VkResult result) {
  switch (result) {
  case VK_SUCCESS:
  case VK_SUBOPTIMAL_KHR:
    return Error::Ok;
  case VK_ERROR_OUT_OF_HOST_MEMORY:
  case VK_ERROR_OUT_OF_DEVICE_MEMORY:
    return Error::OutOfMemory;
  case VK_ERROR_DEVICE_LOST:
    return Error::DeviceLost;
  default:
    return Error::BadState;
  }
}

} // namespace rhi::vulkan
