#pragma once

#include "rhi/rhi.h"

#include <memory>
#include <string>

namespace rhi::vulkan {

class VulkanDevice final : public Device {
public:
  static std::unique_ptr<VulkanDevice> create(const DeviceDesc& desc, Error& error_out, std::string& message_out);

  ~VulkanDevice() override;

  Backend backend() const override;
  void tick() override;

  Surface create_surface(SDL_Window* window) override;
  Error resize_surface(Surface surface, uint32_t width, uint32_t height) override;
  Format surface_format(Surface surface) const override;
  void destroy(Surface surface) override;

  Buffer create_buffer(const BufferDesc& desc) override;
  Texture create_texture(const TextureDesc& desc) override;
  Sampler create_sampler(const SamplerDesc& desc) override;
  Shader create_shader(const ShaderDesc& desc) override;
  BindGroupLayout create_bind_group_layout(const BindGroupLayoutDesc& desc) override;
  BindGroup create_bind_group(const BindGroupDesc& desc) override;
  GraphicsPipeline create_graphics_pipeline(const GraphicsPipelineDesc& desc) override;
  ComputePipeline create_compute_pipeline(const ComputePipelineDesc& desc) override;

  void destroy(Buffer buffer) override;
  void destroy(Texture texture) override;
  void destroy(Sampler sampler) override;
  void destroy(Shader shader) override;
  void destroy(BindGroupLayout layout) override;
  void destroy(BindGroup group) override;
  void destroy(GraphicsPipeline pipeline) override;
  void destroy(ComputePipeline pipeline) override;
  void destroy(Readback readback) override;

  CommandBuffer* acquire_command_buffer() override;
  Fence submit(CommandBuffer* cmd) override;
  Error cancel(CommandBuffer* cmd) override;
  bool is_signaled(Fence fence) const override;
  void release(Fence fence) override;
  ReadbackStatus poll_readback(Readback readback, ReadbackFn on_data) override;

private:
  struct Impl;
  explicit VulkanDevice(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

} // namespace rhi::vulkan
