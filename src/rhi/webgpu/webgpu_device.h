#pragma once

#include "rhi/rhi.h"

#include <cstdint>
#include <memory>

// Emscripten/WebGPU backend (browser only; native builds use VulkanDevice).
// Covers a minimal triangle: buffers, WGSL shader, one pipeline, one bind group,
// single color pass. Textures/samplers and push uniforms are future work.
class WebGPUDevice final : public Device {
public:
  WebGPUDevice();
  ~WebGPUDevice();

  void shutdown();

  RDeviceState state() const override;
  void tick() override;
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

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
