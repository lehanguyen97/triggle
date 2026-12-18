#include "platform/offscreen_capture.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstring>
#include <span>

bool OffscreenCapture::encode(rhi::Device& device, rhi::CommandBuffer& cmd, uint32_t width, uint32_t height) {
  if (pending_readback || width == 0 || height == 0) {
    return false;
  }

  if (!renderer_created) {
    if (!capture_renderer.create(device, rhi::Format::RGBA8_SRGB, &cmd)) {
      capture_renderer.destroy(device);
      return false;
    }
    renderer_created = true;
  }

  if (!offscreen_texture || texture_width != width || texture_height != height) {
    if (offscreen_texture) {
      device.destroy(offscreen_texture);
      offscreen_texture = {};
      texture_width = 0;
      texture_height = 0;
    }
    rhi::TextureDesc tex_desc{};
    tex_desc.format = rhi::Format::RGBA8_SRGB;
    tex_desc.width = width;
    tex_desc.height = height;
    tex_desc.usage = rhi::TextureUsage::ColorTarget | rhi::TextureUsage::CopySrc;
    tex_desc.debug_name = "offscreen_capture";
    offscreen_texture = device.create_texture(tex_desc);
    if (!offscreen_texture) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_texture(offscreen capture) failed");
      return false;
    }
    texture_width = width;
    texture_height = height;
  }

  // WebGPU requires 256-byte row alignment for texture-to-buffer copies.
  const uint32_t row_pitch = (width * 4u + 255u) & ~255u;
  const uint64_t byte_size = static_cast<uint64_t>(row_pitch) * height;
  if (!staging_buffer || staging_capacity < byte_size) {
    if (staging_buffer) {
      device.destroy(staging_buffer);
      staging_buffer = {};
      staging_capacity = 0;
    }
    staging_buffer = device.create_buffer(
      {byte_size, rhi::BufferUsage::CopyDst | rhi::BufferUsage::CopySrc, "offscreen_capture_staging"});
    if (!staging_buffer) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(offscreen capture) failed");
      return false;
    }
    staging_capacity = byte_size;
  }

  capture_renderer.record_frame(cmd, offscreen_texture);

  rhi::CopyPass* copy = cmd.begin_copy_pass();
  if (!copy) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "begin_copy_pass(offscreen capture) failed");
    return false;
  }
  rhi::TextureRegion region{};
  region.width = width;
  region.height = height;
  region.depth = 1;
  copy->copy_texture_to_buffer(offscreen_texture, region, staging_buffer, 0, row_pitch);
  pending_readback = copy->readback_buffer(staging_buffer, 0, byte_size);
  copy->end();
  if (!pending_readback) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "readback_buffer(offscreen capture) failed");
    return false;
  }
  pending_width = width;
  pending_height = height;
  pending_row_pitch = row_pitch;
  return true;
}

rhi::ReadbackStatus OffscreenCapture::poll(rhi::Device& device, std::vector<uint8_t>& out_rgba, uint32_t& out_width,
  uint32_t& out_height) {
  if (!pending_readback) {
    return rhi::ReadbackStatus::BadHandle;
  }

  bool unpack_ok = true;
  const rhi::ReadbackStatus status =
    device.poll_readback(pending_readback, [&](std::span<const std::byte> data) {
      const size_t row_bytes = static_cast<size_t>(pending_width) * 4u;
      const size_t required_bytes = static_cast<size_t>(pending_row_pitch) * pending_height;
      if (data.size() < required_bytes) {
        unpack_ok = false;
        return;
      }
      out_rgba.resize(row_bytes * pending_height);
      const auto* src = reinterpret_cast<const uint8_t*>(data.data());
      uint8_t* dst = out_rgba.data();
      for (uint32_t y = 0; y < pending_height; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * row_bytes, src + static_cast<size_t>(y) * pending_row_pitch,
          row_bytes);
      }
      out_width = pending_width;
      out_height = pending_height;
    });

  if (status != rhi::ReadbackStatus::Pending) {
    pending_readback = {};
    pending_width = 0;
    pending_height = 0;
    pending_row_pitch = 0;
  }
  if (status == rhi::ReadbackStatus::Ready && !unpack_ok) {
    return rhi::ReadbackStatus::Failed;
  }
  return status;
}

bool OffscreenCapture::has_pending() const {
  return static_cast<bool>(pending_readback);
}

void OffscreenCapture::shutdown(rhi::Device& device) {
  if (pending_readback) {
    device.destroy(pending_readback);
    pending_readback = {};
  }
  pending_width = 0;
  pending_height = 0;
  pending_row_pitch = 0;
  if (staging_buffer) {
    device.destroy(staging_buffer);
    staging_buffer = {};
    staging_capacity = 0;
  }
  if (offscreen_texture) {
    device.destroy(offscreen_texture);
    offscreen_texture = {};
    texture_width = 0;
    texture_height = 0;
  }
  if (renderer_created) {
    capture_renderer.destroy(device);
    renderer_created = false;
  }
}
