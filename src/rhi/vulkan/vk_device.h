#pragma once

#include "rhi/rhi.h"

#include <cstdint>
#include <memory>
#include <vector>

enum class VulkanReadbackFormat { Bgra8Srgb, Rgba8Srgb };

struct VulkanSwapchainReadback {
  uint32_t width{0};
  uint32_t height{0};
  uint32_t row_pitch{0};
  VulkanReadbackFormat format{VulkanReadbackFormat::Bgra8Srgb};
  std::vector<uint8_t> pixels;
};

class VulkanDevice final : public Device {
public:
  VulkanDevice();
  ~VulkanDevice();

  void shutdown();

  RErr init(void* sdl_window) override;
  RErr resize(uint32_t w, uint32_t h) override;
  RHandle create_buffer(const RBufferDesc& desc) override;
  RHandle create_texture(const RTextureDesc&) override;
  RHandle create_sampler(const RSamplerDesc&) override;
  RHandle create_shader(const RShaderBlob& blob, const RShaderLayout& layout) override;
  RHandle create_pipeline(const RPipelineDesc& desc) override;
  RHandle create_group(uint8_t group, RHandle* res, size_t n) override;
  RErr upload_buffer(RHandle dst, size_t off, const void* data, size_t size) override;
  RErr upload_texture(RHandle, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, const void*) override;
  RErr destroy(RHandle handle) override;
  Cmd* acquire_cmd() override;
  bool acquire_swapchain(RHandle* out) override;
  RErr submit(Cmd* cmd) override;
  RErr present() override;
  int get_index(RHandle) override;

private:
  friend struct VulkanDeviceTestAccess;

  // Test-only snapshot of the submitted swapchain image, before present.
  RErr readback_swapchain(VulkanSwapchainReadback& readback, bool& supported);

  struct Impl;
  std::unique_ptr<Impl> impl_;
};
