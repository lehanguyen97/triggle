#include "platform/triangle_renderer.h"

#include "platform/app_log.h"
#include "platform/quad_layout.h"
#include "platform/quad_types.h"
#include "platform/triangle_scene.h"

#include <SDL3/SDL.h>

#include <array>

bool TriangleRenderer::create(Device& device, const RShaderBlob& shader_blob) {
  const std::array<PncVertex, 3> vertices = triangle_scene::VERTICES;
  const std::array<uint16_t, 3> indices = triangle_scene::INDICES;
  const QuadGlobalUniform global_uniform = triangle_scene::make_global_uniform();

  vertex_buffer = device.create_buffer({sizeof(vertices), RUse::Vertex, false});
  if (!vertex_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(vertex) failed");
    return false;
  }
  index_buffer = device.create_buffer({sizeof(indices), RUse::Index, false});
  if (!index_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(index) failed");
    return false;
  }
  global_uniform_buffer = device.create_buffer({sizeof(global_uniform), RUse::Uniform, false});
  if (!global_uniform_buffer) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_buffer(global uniform) failed");
    return false;
  }

  if (!app_log::log_rerr("upload_buffer(vertex)",
        device.upload_buffer(vertex_buffer, 0, vertices.data(), sizeof(vertices))) ||
    !app_log::log_rerr("upload_buffer(index)",
      device.upload_buffer(index_buffer, 0, indices.data(), sizeof(indices))) ||
    !app_log::log_rerr("upload_buffer(global uniform)",
      device.upload_buffer(global_uniform_buffer, 0, &global_uniform, sizeof(global_uniform)))) {
    return false;
  }

  RGroupResource group_resources[] = {global_uniform_buffer};
  global_group = device.create_group(quad_shader::QUAD_GLOBAL_SET, group_resources, 1);
  if (!global_group) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_group(global) failed");
    return false;
  }

  const RShaderLayout shader_layout = quad_shader::QUAD_LAYOUT;
  shader = device.create_shader(shader_blob, shader_layout);
  if (!shader) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_shader(quad) failed");
    return false;
  }
  pipeline = device.create_pipeline(make_quad_pipeline_desc(shader));
  if (!pipeline) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "create_pipeline(quad) failed");
    return false;
  }
  return true;
}

void TriangleRenderer::destroy(Device& device) {
  destroy_handle(device, global_group, "global group");
  destroy_handle(device, pipeline, "pipeline");
  destroy_handle(device, shader, "shader");
  destroy_handle(device, index_buffer, "index buffer");
  destroy_handle(device, vertex_buffer, "vertex buffer");
  destroy_handle(device, global_uniform_buffer, "global uniform buffer");
}

void TriangleRenderer::record_frame(Cmd& cmd, RTextureHandle swapchain) const {
  RPassDesc pass{};
  pass.color = swapchain;
  pass.depth = {};
  pass.load_c = RLoad::Clear;
  pass.load_d = RLoad::DontCare;
  pass.store_c = RStore::Store;
  pass.store_d = RStore::Discard;
  pass.clear_c[0] = triangle_scene::CLEAR_COLOR[0];
  pass.clear_c[1] = triangle_scene::CLEAR_COLOR[1];
  pass.clear_c[2] = triangle_scene::CLEAR_COLOR[2];
  pass.clear_c[3] = triangle_scene::CLEAR_COLOR[3];
  pass.clear_d = 1.0F;

  cmd.begin_render_pass(pass);
  cmd.bind_pipeline(pipeline);
  cmd.bind_group(quad_shader::QUAD_GLOBAL_SET, global_group);
  cmd.bind_vertex(vertex_buffer);
  cmd.bind_index(index_buffer);
  cmd.draw_indexed(0, 3, 1);
  cmd.end_pass();
}

template <typename Tag> void TriangleRenderer::destroy_handle(Device& device, RHandle<Tag>& handle, const char* name) {
  if (!handle) {
    return;
  }
  const RHandle<Tag> destroyed = handle;
  handle = {};
  if (!app_log::log_rerr(name, device.destroy(destroyed))) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Failed to destroy %s", name);
  }
}
