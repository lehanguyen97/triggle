#pragma once

#include "../rhi.h"

#include <cstdint>

#include <volk/volk.h>

// VMA integrates with Volk, so Volk must be included first.
#include <vma/vk_mem_alloc.h>

namespace rhi::vulkan {

inline constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

[[nodiscard]] inline RErr vk_result_to_r_err(VkResult result) {
  switch (result) {
  case VK_SUCCESS:
  case VK_SUBOPTIMAL_KHR:
    return RErr::Ok;
  case VK_ERROR_OUT_OF_HOST_MEMORY:
  case VK_ERROR_OUT_OF_DEVICE_MEMORY:
    return RErr::OOM;
  case VK_ERROR_DEVICE_LOST:
    return RErr::DeviceLost;
  default:
    return RErr::BadState;
  }
}

} // namespace rhi::vulkan
