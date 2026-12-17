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

// Version of the public test-capture interface below. Bump whenever the
// readback semantics or VulkanSwapchainReadback change.
inline constexpr uint32_t VULKAN_TEST_CAPTURE_VERSION = 1;

class VulkanDevice final : public Device {
public:
  VulkanDevice();
  ~VulkanDevice();

  void shutdown();

  RDeviceState state() const override;
  RErr init(void* sdl_window) override;
  RErr resize(uint32_t w, uint32_t h) override;
  RBufferHandle create_buffer(const RBufferDesc& desc) override;
  RTextureHandle create_texture(const RTextureDesc&) override;
  RSamplerHandle create_sampler(const RSamplerDesc&) override;
  RShaderHandle create_shader(const RShaderBlob& blob, const RShaderLayout& layout) override;
  RPipelineHandle create_pipeline(const RPipelineDesc& desc) override;
  RGroupHandle create_group(uint8_t group, const RGroupResource* res, size_t n) override;
  RErr upload_buffer(RBufferHandle dst, size_t off, const void* data, size_t size) override;
  RErr upload_texture(RTextureHandle, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, const void*) override;
  RErr destroy(RResourceHandle handle) override;
  Cmd* acquire_cmd() override;
  bool acquire_swapchain(RTextureHandle* out) override;
  RErr submit(Cmd* cmd) override;
  RErr cancel(Cmd* cmd) override;
  RErr present() override;
  int get_index(RResourceHandle) override;

  // Test-capture interface v1 (VULKAN_TEST_CAPTURE_VERSION): snapshot the
  // just-submitted swapchain image into host RGBA bytes before present.
  // Repeatable once per submitted frame. Query supports_swapchain_readback()
  // first; readback_swapchain() returns BadState when readback is unsupported.
  bool supports_swapchain_readback();
  RErr readback_swapchain(VulkanSwapchainReadback& readback);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
