#include "platform/triangle_renderer.h"

#include "platform/app_log.h"
#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "platform/triangle_scene.h"
#include "quad_wgsl.h"
#ifndef __EMSCRIPTEN__
#include "quad_spv.h"
#endif

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <span>

namespace {

std::span<const std::byte> quad_shader_bytes(rhi::Backend backend) {
  if (backend == rhi::Backend::WebGPU) {
    return std::as_bytes(std::span<const uint8_t>(QUAD_WGSL, QUAD_WGSL_SIZE));
  }
#ifndef __EMSCRIPTEN__
  if (backend == rhi::Backend::Vulkan) {
    return std::as_bytes(std::span<const uint8_t>(QUAD_SPV, QUAD_SPV_SIZE));
  }
#endif
  return {};
}

} // namespace

bool TriangleRenderer::create(rhi::Device& device, rhi::Format color_format, rhi::CommandBuffer* upload_cmd) {
  const std::array<PncVertex, 3> vertices = triangle_scene::VERTICES;
  const std::array<uint16_t, 3> indices = triangle_scene::INDICES;
  const QuadGlobalUniform global_uniform = triangle_scene::make_global_uniform();

  vertex_buffer = device.create_buffer({sizeof(vertices), rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst});
  if (!vertex_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(vertex) failed");
    return false;
  }
  index_buffer = device.create_buffer({sizeof(indices), rhi::BufferUsage::Index | rhi::BufferUsage::CopyDst});
  if (!index_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(index) failed");
    return false;
  }
  global_uniform_buffer =
    device.create_buffer({sizeof(global_uniform), rhi::BufferUsage::Uniform | rhi::BufferUsage::CopyDst});
  if (!global_uniform_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(global uniform) failed");
    return false;
  }

  global_layout = device.create_bind_group_layout({quad_shader::QUAD_GLOBAL_BINDINGS});
  if (!global_layout) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_bind_group_layout(global) failed");
    return false;
  }

  const std::array<rhi::BindGroupEntry, 1> entries = {{
    {quad_shader::QUAD_GLOBAL_BINDING, global_uniform_buffer, 0, sizeof(global_uniform), {}, {}},
  }};
  global_group = device.create_bind_group({global_layout, entries});
  if (!global_group) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_bind_group(global) failed");
    return false;
  }

  const std::span<const std::byte> code = quad_shader_bytes(device.backend());
  if (code.empty()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "no quad shader bytecode for backend");
    return false;
  }
  shader = device.create_shader({code});
  if (!shader) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_shader(quad) failed");
    return false;
  }

  const QuadPipelineDesc pipeline_cfg = make_quad_pipeline_desc(shader, global_layout, color_format);
  pipeline = device.create_graphics_pipeline(pipeline_cfg.desc());
  if (!pipeline) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_graphics_pipeline(quad) failed");
    return false;
  }

  const bool owns_cmd = upload_cmd == nullptr;
  rhi::CommandBuffer* cmd = owns_cmd ? device.acquire_command_buffer() : upload_cmd;
  if (!cmd) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "acquire_command_buffer(upload) failed");
    return false;
  }
  rhi::CopyPass* copy = cmd->begin_copy_pass();
  if (!copy) {
    if (owns_cmd) {
      (void)device.cancel(cmd);
    }
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "begin_copy_pass(upload) failed");
    return false;
  }
  copy->upload_buffer(vertex_buffer, 0, std::as_bytes(std::span(vertices)));
  copy->upload_buffer(index_buffer, 0, std::as_bytes(std::span(indices)));
  copy->upload_buffer(global_uniform_buffer, 0, std::as_bytes(std::span(&global_uniform, 1)));
  copy->end();
  if (owns_cmd) {
    const rhi::Fence upload_fence = device.submit(cmd);
    if (!upload_fence) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "submit(upload) failed");
      return false;
    }
    device.release(upload_fence);
  }
  return true;
}

void TriangleRenderer::destroy(rhi::Device& device) {
  if (global_group) {
    device.destroy(global_group);
    global_group = {};
  }
  if (pipeline) {
    device.destroy(pipeline);
    pipeline = {};
  }
  if (shader) {
    device.destroy(shader);
    shader = {};
  }
  if (global_layout) {
    device.destroy(global_layout);
    global_layout = {};
  }
  if (index_buffer) {
    device.destroy(index_buffer);
    index_buffer = {};
  }
  if (vertex_buffer) {
    device.destroy(vertex_buffer);
    vertex_buffer = {};
  }
  if (global_uniform_buffer) {
    device.destroy(global_uniform_buffer);
    global_uniform_buffer = {};
  }
}

void TriangleRenderer::record_frame(rhi::CommandBuffer& cmd, rhi::Texture target) const {
  rhi::ColorAttachment color{};
  color.texture = target;
  color.load_op = rhi::LoadOp::Clear;
  color.store_op = rhi::StoreOp::Store;
  color.clear_color[0] = triangle_scene::CLEAR_COLOR[0];
  color.clear_color[1] = triangle_scene::CLEAR_COLOR[1];
  color.clear_color[2] = triangle_scene::CLEAR_COLOR[2];
  color.clear_color[3] = triangle_scene::CLEAR_COLOR[3];

  rhi::RenderPassDesc pass_desc{};
  pass_desc.color_attachments = std::span(&color, 1);

  rhi::RenderPass* pass = cmd.begin_render_pass(pass_desc);
  if (!pass) {
    return;
  }
  pass->bind_pipeline(pipeline);
  pass->bind_group(quad_shader::QUAD_GLOBAL_SET, global_group);
  pass->bind_vertex_buffer(0, vertex_buffer);
  pass->bind_index_buffer(index_buffer, rhi::IndexType::Uint16);
  pass->draw_indexed(3, 1, 0, 0, 0);
  pass->end();
}
