#pragma once

#include "rhi/rhi.h"

// M1 triangle scene renderer: owns the GPU resources backing the shared
// triangle_scene geometry and encodes one clear+draw pass per frame. The
// application owns the device lifecycle and the acquire/submit/present flow;
// this class only creates, records, and destroys. Backend-agnostic: all
// device access goes through the RHI Device interface.
class TriangleRenderer {
public:
  // Creates buffers, bind group, shader, and pipeline from the
  // platform-provided shader blob (SPIR-V natively, WGSL on web). On
  // failure partial handles stay null; destroy() remains safe to call.
  bool create(Device& device, const RShaderBlob& shader_blob);
  // Destroys all created handles in reverse creation order; null-safe.
  void destroy(Device& device);
  // Encodes the color pass for `swapchain` into `cmd`: clear, bind, draw.
  void record_frame(Cmd& cmd, RHandle swapchain) const;

private:
  void destroy_handle(Device& device, RHandle& handle, const char* name);

  RHandle vertex_buffer = 0;
  RHandle index_buffer = 0;
  RHandle global_uniform_buffer = 0;
  RHandle global_group = 0;
  RHandle shader = 0;
  RHandle pipeline = 0;
};
