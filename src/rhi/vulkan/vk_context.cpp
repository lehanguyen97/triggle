#include "vk_context.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdio>
#include <string_view>
#include <vector>

namespace rhi::vulkan {
namespace {

bool has_instance_layer(const char* layer_name) {
  uint32_t count = 0;
  if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS || count == 0) {
    return false;
  }
  std::vector<VkLayerProperties> layers(count);
  if (vkEnumerateInstanceLayerProperties(&count, layers.data()) != VK_SUCCESS) {
    return false;
  }
  for (const VkLayerProperties& layer : layers) {
    if (std::string_view{layer.layerName} == layer_name) {
      return true;
    }
  }
  return false;
}

bool has_instance_extension(const char* extension_name) {
  uint32_t count = 0;
  if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS || count == 0) {
    return false;
  }
  std::vector<VkExtensionProperties> extensions(count);
  if (vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()) != VK_SUCCESS) {
    return false;
  }
  for (const VkExtensionProperties& ext : extensions) {
    if (std::string_view{ext.extensionName} == extension_name) {
      return true;
    }
  }
  return false;
}

Error has_device_extension(VkPhysicalDevice physical_device, const char* extension_name, bool& supported) {
  supported = false;
  uint32_t count = 0;
  VkResult result = vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &count, nullptr);
  if (result != VK_SUCCESS) {
    return vk_result_to_error(result);
  }
  if (count == 0) {
    return Error::Ok;
  }
  std::vector<VkExtensionProperties> extensions(count);
  result = vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &count, extensions.data());
  if (result != VK_SUCCESS) {
    return vk_result_to_error(result);
  }
  extensions.resize(count);
  for (const VkExtensionProperties& extension : extensions) {
    if (std::string_view{extension.extensionName} == extension_name) {
      supported = true;
      break;
    }
  }
  return Error::Ok;
}

bool has_required_features(VkPhysicalDevice physical_device) {
  VkPhysicalDeviceVulkan13Features available_13{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
  };
  VkPhysicalDeviceFeatures2 features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
    .pNext = &available_13,
  };
  vkGetPhysicalDeviceFeatures2(physical_device, &features);
  return available_13.dynamicRendering == VK_TRUE && available_13.synchronization2 == VK_TRUE;
}

bool find_graphics_compute_family(VkPhysicalDevice physical_device, uint32_t& queue_family) {
  uint32_t family_count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, nullptr);
  if (family_count == 0) {
    return false;
  }
  std::vector<VkQueueFamilyProperties> families(family_count);
  vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &family_count, families.data());
  families.resize(family_count);

  const VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
  for (uint32_t index = 0; index < family_count; ++index) {
    if (families[index].queueCount > 0 && (families[index].queueFlags & required) == required) {
      queue_family = index;
      return true;
    }
  }
  return false;
}

Error select_physical_device(VkInstance instance, VkPhysicalDevice& selected_device, uint32_t& selected_queue_family,
  bool& swapchain_supported) {
  uint32_t device_count = 0;
  VkResult result = vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
  if (result != VK_SUCCESS) {
    return vk_result_to_error(result);
  }
  if (device_count == 0) {
    return Error::Unsupported;
  }

  std::vector<VkPhysicalDevice> devices(device_count);
  result = vkEnumeratePhysicalDevices(instance, &device_count, devices.data());
  if (result != VK_SUCCESS) {
    return vk_result_to_error(result);
  }
  devices.resize(device_count);

  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device, &properties);
    if (properties.apiVersion < VK_API_VERSION_1_3 || !has_required_features(device)) {
      continue;
    }
    uint32_t queue_family = 0;
    if (!find_graphics_compute_family(device, queue_family)) {
      continue;
    }
    bool has_swapchain = false;
    const Error ext_err = has_device_extension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME, has_swapchain);
    if (ext_err != Error::Ok) {
      return ext_err;
    }
    selected_device = device;
    selected_queue_family = queue_family;
    swapchain_supported = has_swapchain;
    return Error::Ok;
  }
  return Error::Unsupported;
}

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

} // namespace

VulkanContext::~VulkanContext() {
  shutdown();
}

Error VulkanContext::init(const DeviceDesc& desc, std::string& error_message) {
  if (initialized_ || volk_initialized_) {
    error_message = "VulkanContext already initialized";
    return Error::BadState;
  }

  auto fail = [this, &error_message](Error error, const char* msg) {
    error_message = msg;
    shutdown();
    return error;
  };
  auto fail_vk = [this, &fail](VkResult result, const char* msg) {
    if (result == VK_ERROR_DEVICE_LOST) {
      mark_device_lost();
    }
    return fail(vk_result_to_error(result), msg);
  };

  PFN_vkGetInstanceProcAddr get_instance_proc_addr =
    reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
  if (get_instance_proc_addr != nullptr) {
    volkInitializeCustom(get_instance_proc_addr);
    volk_initialized_ = true;
  } else {
    const VkResult init_result = volkInitialize();
    if (init_result != VK_SUCCESS) {
      return fail_vk(init_result, "Failed to load Vulkan loader");
    }
    volk_initialized_ = true;
  }

  if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
    return fail(Error::Unsupported, "Vulkan 1.3 instance is required");
  }

  std::vector<const char*> instance_extensions;
  if (get_instance_proc_addr != nullptr) {
    uint32_t sdl_extension_count = 0;
    const char* const* sdl_extensions = SDL_Vulkan_GetInstanceExtensions(&sdl_extension_count);
    if (sdl_extensions != nullptr && sdl_extension_count > 0) {
      instance_extensions.assign(sdl_extensions, sdl_extensions + sdl_extension_count);
      surface_extensions_enabled = true;
    }
  }

  bool portability_enumeration_enabled = false;
  if (has_instance_extension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
    bool already_present = false;
    for (const char* ext : instance_extensions) {
      if (std::string_view{ext} == VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) {
        already_present = true;
        break;
      }
    }
    if (!already_present) {
      instance_extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    }
    portability_enumeration_enabled = true;
  }

  const char* const validation_layer_name = "VK_LAYER_KHRONOS_validation";
  bool validation_enabled = false;
  bool debug_utils_enabled = false;
  bool validation_features_enabled = false;

  if (desc.enable_validation && has_instance_layer(validation_layer_name)) {
    validation_enabled = true;
    if (has_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
      instance_extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
      debug_utils_enabled = true;
    }
    if (has_instance_extension(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME)) {
      instance_extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
      validation_features_enabled = true;
    }
  }

  const VkValidationFeatureEnableEXT enabled_validation_features[] = {
    VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT,
  };
  VkDebugUtilsMessengerCreateInfoEXT debug_messenger_ci{
    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .pNext = nullptr,
    .flags = 0,
    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
    .pfnUserCallback = debug_messenger_callback,
    .pUserData = nullptr,
  };
  VkValidationFeaturesEXT validation_features{
    .sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
    .pNext = debug_utils_enabled ? static_cast<void*>(&debug_messenger_ci) : nullptr,
    .enabledValidationFeatureCount = 1,
    .pEnabledValidationFeatures = enabled_validation_features,
    .disabledValidationFeatureCount = 0,
    .pDisabledValidationFeatures = nullptr,
  };

  const char* const app_name = (desc.app_name != nullptr && desc.app_name[0] != '\0') ? desc.app_name : "triggle";
  VkApplicationInfo app_info{
    .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pNext = nullptr,
    .pApplicationName = app_name,
    .applicationVersion = 1,
    .pEngineName = "triggle",
    .engineVersion = 1,
    .apiVersion = VK_API_VERSION_1_3,
  };

  const char* const validation_layers[] = {validation_layer_name};
  VkInstanceCreateInfo instance_ci{
    .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = portability_enumeration_enabled ? VkInstanceCreateFlags{VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR}
                                             : VkInstanceCreateFlags{0},
    .pApplicationInfo = &app_info,
    .enabledLayerCount = validation_enabled ? 1u : 0u,
    .ppEnabledLayerNames = validation_enabled ? validation_layers : nullptr,
    .enabledExtensionCount = static_cast<uint32_t>(instance_extensions.size()),
    .ppEnabledExtensionNames = instance_extensions.empty() ? nullptr : instance_extensions.data(),
  };
  if (validation_features_enabled) {
    instance_ci.pNext = &validation_features;
  } else if (debug_utils_enabled) {
    instance_ci.pNext = &debug_messenger_ci;
  }

  VkInstance new_instance = VK_NULL_HANDLE;
  VkResult result = vkCreateInstance(&instance_ci, nullptr, &new_instance);
  if (result != VK_SUCCESS) {
    return fail_vk(result, "vkCreateInstance failed");
  }
  instance = new_instance;
  volkLoadInstance(instance);

  if (debug_utils_enabled && vkCreateDebugUtilsMessengerEXT != nullptr) {
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    result = vkCreateDebugUtilsMessengerEXT(instance, &debug_messenger_ci, nullptr, &messenger);
    if (result != VK_SUCCESS) {
      return fail_vk(result, "vkCreateDebugUtilsMessengerEXT failed");
    }
    debug_messenger_ = messenger;
  }

  VkPhysicalDevice selected_device = VK_NULL_HANDLE;
  uint32_t selected_queue_family = 0;
  bool has_swapchain = false;
  const Error selection_result =
    select_physical_device(instance, selected_device, selected_queue_family, has_swapchain);
  if (selection_result != Error::Ok) {
    return fail(selection_result, "No Vulkan 1.3 physical device with dynamicRendering & synchronization2 found");
  }
  physical_device = selected_device;
  queue_family = selected_queue_family;
  swapchain_extension_enabled = surface_extensions_enabled && has_swapchain;

  VkPhysicalDeviceFeatures supported_features{};
  vkGetPhysicalDeviceFeatures(physical_device, &supported_features);
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(physical_device, &properties);

  VkPhysicalDeviceFeatures enabled_core_features{};
  if (supported_features.samplerAnisotropy == VK_TRUE) {
    enabled_core_features.samplerAnisotropy = VK_TRUE;
    anisotropy_enabled = true;
    max_sampler_anisotropy = properties.limits.maxSamplerAnisotropy;
  }
  if (supported_features.fillModeNonSolid == VK_TRUE) {
    enabled_core_features.fillModeNonSolid = VK_TRUE;
    fill_mode_non_solid_enabled = true;
  }

  const float queue_priority = 1.0f;
  VkDeviceQueueCreateInfo queue_ci{
    .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .queueFamilyIndex = queue_family,
    .queueCount = 1,
    .pQueuePriorities = &queue_priority,
  };
  VkPhysicalDeviceVulkan13Features enabled_13_features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
    .synchronization2 = VK_TRUE,
    .dynamicRendering = VK_TRUE,
  };
  std::vector<const char*> device_extensions;
  if (swapchain_extension_enabled) {
    device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  }
  bool has_portability_subset = false;
  if (has_device_extension(physical_device, "VK_KHR_portability_subset", has_portability_subset) == Error::Ok &&
    has_portability_subset) {
    device_extensions.push_back("VK_KHR_portability_subset");
  }
  VkDeviceCreateInfo device_ci{
    .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
    .pNext = &enabled_13_features,
    .flags = 0,
    .queueCreateInfoCount = 1,
    .pQueueCreateInfos = &queue_ci,
    .enabledLayerCount = 0,
    .ppEnabledLayerNames = nullptr,
    .enabledExtensionCount = static_cast<uint32_t>(device_extensions.size()),
    .ppEnabledExtensionNames = device_extensions.empty() ? nullptr : device_extensions.data(),
    .pEnabledFeatures = &enabled_core_features,
  };

  VkDevice new_device = VK_NULL_HANDLE;
  result = vkCreateDevice(physical_device, &device_ci, nullptr, &new_device);
  if (result != VK_SUCCESS) {
    return fail_vk(result, "vkCreateDevice failed");
  }
  device = new_device;
  volkLoadDevice(device);

  VkQueue selected_queue = VK_NULL_HANDLE;
  vkGetDeviceQueue(device, queue_family, 0, &selected_queue);
  if (selected_queue == VK_NULL_HANDLE) {
    return fail(Error::BadState, "vkGetDeviceQueue returned null");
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
    return fail_vk(result, "vmaImportVulkanFunctionsFromVolk failed");
  }
  allocator_ci.pVulkanFunctions = &vulkan_functions;

  VmaAllocator new_allocator = VK_NULL_HANDLE;
  result = vmaCreateAllocator(&allocator_ci, &new_allocator);
  if (result != VK_SUCCESS) {
    return fail_vk(result, "vmaCreateAllocator failed");
  }
  allocator = new_allocator;
  initialized_ = true;
  return Error::Ok;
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
  surface_extensions_enabled = false;
  swapchain_extension_enabled = false;
  anisotropy_enabled = false;
  fill_mode_non_solid_enabled = false;
  max_sampler_anisotropy = 1.0f;
  lost_ = false;
  initialized_ = false;
}

} // namespace rhi::vulkan
