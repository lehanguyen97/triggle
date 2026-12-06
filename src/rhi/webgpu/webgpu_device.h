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

  // Browser adapter/device requests are asynchronous: init returns Ok while
  // the device is still pending. The platform skips frames until is_ready().
  bool is_ready() const;
  bool is_failed() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
