#pragma once

#include "platform/triangle_renderer.h"
#include "rhi/rhi.h"

#include <cstdint>
#include <vector>

class OffscreenCapture {
public:
  bool encode(rhi::Device& device, rhi::CommandBuffer& cmd, uint32_t width, uint32_t height);
  rhi::ReadbackStatus poll(rhi::Device& device, std::vector<uint8_t>& out_rgba, uint32_t& out_width,
    uint32_t& out_height);
  bool has_pending() const;
  void shutdown(rhi::Device& device);

private:
  TriangleRenderer capture_renderer;
  bool renderer_created = false;
  rhi::Texture offscreen_texture{};
  uint32_t texture_width = 0;
  uint32_t texture_height = 0;
  rhi::Buffer staging_buffer{};
  uint64_t staging_capacity = 0;
  rhi::Readback pending_readback{};
  uint32_t pending_width = 0;
  uint32_t pending_height = 0;
  uint32_t pending_row_pitch = 0;
};
