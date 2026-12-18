#pragma once

#include "rhi/rhi.h"

class TriangleRenderer {
public:
  // On failure partial handles stay null; destroy() remains safe to call.
  // Passing an active upload_cmd encodes buffer uploads onto it without acquiring a second command buffer.
  bool create(rhi::Device& device, rhi::Format color_format, rhi::CommandBuffer* upload_cmd = nullptr);
  void destroy(rhi::Device& device);
  void record_frame(rhi::CommandBuffer& cmd, rhi::Texture target) const;

private:
  rhi::Buffer vertex_buffer{};
  rhi::Buffer index_buffer{};
  rhi::Buffer global_uniform_buffer{};
  rhi::BindGroupLayout global_layout{};
  rhi::BindGroup global_group{};
  rhi::Shader shader{};
  rhi::GraphicsPipeline pipeline{};
};
