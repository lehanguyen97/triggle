#include "vk_context.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdio>
#include <string_view>
#include <vector>

namespace rhi::vulkan {
namespace {

RErr has_swapchain_extension(VkPhysicalDevice physical_device, bool& supported) {
  supported = false;

  uint32_t extension_count = 0;
  VkResult result = vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, nullptr);
  if (result != VK_SUCCESS) {
    return vk_result_to_r_err(result);
  }
  if (extension_count == 0) {
    return RErr::Ok;
  }

  std::vector<VkExtensionProperties> extensions(extension_count);
  result = vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &extension_count, extensions.data());
  if (result != VK_SUCCESS) {
    return vk_result_to_r_err(result);
  }
  extensions.resize(extension_count);

  for (const VkExtensionProperties& extension : extensions) {
    if (std::string_view{extension.extensionName} == VK_KHR_SWAPCHAIN_EXTENSION_NAME) {
      supported = true;
      break;
    }
  }
  return RErr::Ok;
}

bool has_required_features(VkPhysicalDevice physical_device) {
  VkPhysicalDeviceVulkan13Features available_features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
  };
  VkPhysicalDeviceFeatures2 features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
    .pNext = &available_features,
  };
  vkGetPhysicalDeviceFeatures2(physical_device, &features);
  return available_features.dynamicRendering == VK_TRUE && available_features.synchronization2 == VK_TRUE;
}

RErr find_graphics_present_family(VkPhysicalDevice physical_device, VkSurfaceKHR surface, bool& found,
  uint32_t& queue_family) {
  found = false;

  uint32_t family_count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, nullptr);
  if (family_count == 0) {
    return RErr::Ok;
  }

  std::vector<VkQueueFamilyProperties> families(family_count);
  vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, families.data());
  families.resize(family_count);

  for (uint32_t index = 0; index < family_count; ++index) {
    const VkQueueFamilyProperties& family = families[index];
    if (family.queueCount == 0 || (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
      continue;
    }

    VkBool32 present_supported = VK_FALSE;
    VkResult result = vkGetPhysicalDeviceSurfaceSupportKHR(physical_device, index, surface, &present_supported);
    if (result != VK_SUCCESS) {
      return vk_result_to_r_err(result);
    }
    if (present_supported == VK_TRUE) {
      found = true;
      queue_family = index;
      return RErr::Ok;
    }
  }
  return RErr::Ok;
}

RErr select_physical_device(VkInstance instance, VkSurfaceKHR surface, VkPhysicalDevice& selected_device,
  uint32_t& selected_queue_family) {
  uint32_t device_count = 0;
  VkResult result = vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
  if (result != VK_SUCCESS) {
    return vk_result_to_r_err(result);
  }
  if (device_count == 0) {
    return RErr::BadState;
  }

  std::vector<VkPhysicalDevice> devices(device_count);
  result = vkEnumeratePhysicalDevices(instance, &device_count, devices.data());
  if (result != VK_SUCCESS) {
    return vk_result_to_r_err(result);
  }
  devices.resize(device_count);

  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device, &properties);
    if (properties.apiVersion < VK_API_VERSION_1_3 || !has_required_features(device)) {
      continue;
    }

    bool swapchain_supported = false;
    RErr extension_result = has_swapchain_extension(device, swapchain_supported);
    if (extension_result != RErr::Ok) {
      return extension_result;
    }
    if (!swapchain_supported) {
      continue;
    }

    bool family_found = false;
    uint32_t queue_family = 0;
    RErr family_result = find_graphics_present_family(device, surface, family_found, queue_family);
    if (family_result != RErr::Ok) {
      return family_result;
    }
    if (family_found) {
      selected_device = device;
      selected_queue_family = queue_family;
      return RErr::Ok;
    }
  }
  return RErr::BadState;
}

#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
VKAPI_ATTR VkBool32 VKAPI_CALL debug_messenger_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
  VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* callback_data, void*) {
  const char* level = "message";
  if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0) {
    level = "warning";
  }
  if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
    level = "error";
  }
  if (callback_data->pMessageIdName != nullptr) {
    std::fprintf(stderr, "Vulkan validation %s [%s]: %s\n", level, callback_data->pMessageIdName,
      callback_data->pMessage);
  } else {
    std::fprintf(stderr, "Vulkan validation %s: %s\n", level, callback_data->pMessage);
  }
  return VK_FALSE;
}
#endif

} // namespace

VulkanContext::~VulkanContext() {
  shutdown();
}

RErr VulkanContext::init(SDL_Window* sdl_window) {
  if (initialized_ || volk_initialized_) {
    return RErr::BadState;
  }
  if (sdl_window == nullptr) {
    return RErr::BadState;
  }
  window = sdl_window;

  auto fail = [this](RErr error) {
    shutdown();
    return error;
  };
  auto fail_vk = [this, &fail](VkResult result) {
    if (result == VK_ERROR_DEVICE_LOST) {
      mark_device_lost();
    }
    return fail(vk_result_to_r_err(result));
  };

  PFN_vkGetInstanceProcAddr get_instance_proc_addr =
    reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
  if (get_instance_proc_addr == nullptr) {
    return fail(RErr::BadState);
  }
  volkInitializeCustom(get_instance_proc_addr);
  volk_initialized_ = true;
  if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
    return fail(RErr::BadState);
  }

  uint32_t sdl_extension_count = 0;
  const char* const* sdl_extensions = SDL_Vulkan_GetInstanceExtensions(&sdl_extension_count);
  if (sdl_extension_count > 0 && sdl_extensions == nullptr) {
    return fail(RErr::BadState);
  }

  std::vector<const char*> instance_extensions;
  if (sdl_extension_count > 0) {
    instance_extensions.assign(sdl_extensions, sdl_extensions + sdl_extension_count);
  }

  const char* const* enabled_layers = nullptr;
  uint32_t enabled_layer_count = 0;
  VkDebugUtilsMessengerCreateInfoEXT debug_messenger_ci{};
#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
  const VkValidationFeatureEnableEXT enabled_validation_features[] = {
    VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT,
  };
  VkValidationFeaturesEXT validation_features{
    .sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
    .pNext = &debug_messenger_ci,
    .enabledValidationFeatureCount = 1,
    .pEnabledValidationFeatures = enabled_validation_features,
  };
  debug_messenger_ci = VkDebugUtilsMessengerCreateInfoEXT{
    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
    .pfnUserCallback = debug_messenger_callback,
  };
  const char* const validation_layer[] = {"VK_LAYER_KHRONOS_validation"};
  enabled_layers = validation_layer;
  enabled_layer_count = 1;
  instance_extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  instance_extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
#endif

  VkApplicationInfo app_info{
    .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pApplicationName = "triggle",
    .applicationVersion = 1,
    .pEngineName = "triggle",
    .engineVersion = 1,
    .apiVersion = VK_API_VERSION_1_3,
  };
  VkInstanceCreateInfo instance_ci{
    .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
    .pNext = nullptr,
    .pApplicationInfo = &app_info,
    .enabledLayerCount = enabled_layer_count,
    .ppEnabledLayerNames = enabled_layers,
    .enabledExtensionCount = static_cast<uint32_t>(instance_extensions.size()),
    .ppEnabledExtensionNames = instance_extensions.data(),
  };
#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
  instance_ci.pNext = &validation_features;
#endif

  VkInstance new_instance = VK_NULL_HANDLE;
  VkResult result = vkCreateInstance(&instance_ci, nullptr, &new_instance);
  if (result != VK_SUCCESS) {
    return fail_vk(result);
  }
  instance = new_instance;
  volkLoadInstance(instance);

#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  result = vkCreateDebugUtilsMessengerEXT(instance, &debug_messenger_ci, nullptr, &messenger);
  if (result != VK_SUCCESS) {
    return fail_vk(result);
  }
  debug_messenger_ = messenger;
#endif

  VkSurfaceKHR new_surface = VK_NULL_HANDLE;
  if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &new_surface)) {
    return fail(RErr::BadState);
  }
  surface = new_surface;

  VkPhysicalDevice selected_device = VK_NULL_HANDLE;
  uint32_t selected_queue_family = 0;
  RErr selection_result = select_physical_device(instance, surface, selected_device, selected_queue_family);
  if (selection_result != RErr::Ok) {
    return fail(selection_result);
  }
  physical_device = selected_device;
  queue_family = selected_queue_family;

  const float queue_priority = 1.0f;
  VkDeviceQueueCreateInfo queue_ci{
    .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
    .queueFamilyIndex = queue_family,
    .queueCount = 1,
    .pQueuePriorities = &queue_priority,
  };
  VkPhysicalDeviceVulkan13Features enabled_features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
    .synchronization2 = VK_TRUE,
    .dynamicRendering = VK_TRUE,
  };
  const char* const device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo device_ci{
    .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
    .pNext = &enabled_features,
    .queueCreateInfoCount = 1,
    .pQueueCreateInfos = &queue_ci,
    .enabledExtensionCount = 1,
    .ppEnabledExtensionNames = device_extensions,
  };

  VkDevice new_device = VK_NULL_HANDLE;
  result = vkCreateDevice(physical_device, &device_ci, nullptr, &new_device);
  if (result != VK_SUCCESS) {
    return fail_vk(result);
  }
  device = new_device;
  volkLoadDevice(device);

  VkQueue selected_queue = VK_NULL_HANDLE;
  vkGetDeviceQueue(device, queue_family, 0, &selected_queue);
  if (selected_queue == VK_NULL_HANDLE) {
    return fail(RErr::BadState);
  }
  queue = selected_queue;

  VmaAllocatorCreateInfo allocator_ci{
    .flags = 0,
    .physicalDevice = physical_device,
    .device = device,
    .instance = instance,
    .vulkanApiVersion = VK_API_VERSION_1_3,
  };
  VmaVulkanFunctions vulkan_functions{};
  result = vmaImportVulkanFunctionsFromVolk(&allocator_ci, &vulkan_functions);
  if (result != VK_SUCCESS) {
    return fail_vk(result);
  }
  allocator_ci.pVulkanFunctions = &vulkan_functions;

  VmaAllocator new_allocator = VK_NULL_HANDLE;
  result = vmaCreateAllocator(&allocator_ci, &new_allocator);
  if (result != VK_SUCCESS) {
    return fail_vk(result);
  }
  allocator = new_allocator;
  initialized_ = true;
  return RErr::Ok;
}

void VulkanContext::shutdown() noexcept {
  if (device != VK_NULL_HANDLE && !lost_) {
    (void)vkDeviceWaitIdle(device);
  }
  if (allocator != VK_NULL_HANDLE) {
    vmaDestroyAllocator(allocator);
    allocator = VK_NULL_HANDLE;
  }
  if (device != VK_NULL_HANDLE) {
    vkDestroyDevice(device, nullptr);
    device = VK_NULL_HANDLE;
  }
  if (surface != VK_NULL_HANDLE) {
    SDL_Vulkan_DestroySurface(instance, surface, nullptr);
    surface = VK_NULL_HANDLE;
  }
  if (debug_messenger_ != VK_NULL_HANDLE) {
    vkDestroyDebugUtilsMessengerEXT(instance, debug_messenger_, nullptr);
    debug_messenger_ = VK_NULL_HANDLE;
  }
  if (instance != VK_NULL_HANDLE) {
    vkDestroyInstance(instance, nullptr);
    instance = VK_NULL_HANDLE;
  }
  if (volk_initialized_) {
    volkFinalize();
    volk_initialized_ = false;
  }

  physical_device = VK_NULL_HANDLE;
  queue = VK_NULL_HANDLE;
  queue_family = 0;
  window = nullptr;
  lost_ = false;
  initialized_ = false;
}

} // namespace rhi::vulkan
