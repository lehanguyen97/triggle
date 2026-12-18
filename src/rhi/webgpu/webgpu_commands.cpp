#include "rhi/webgpu/webgpu_device_impl.h"
#include "rhi/webgpu/webgpu_translate.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace rhi::webgpu {

bool WebGPUDevice::Impl::ensure_push_uniform_resources() {
  if (push_bg != nullptr) {
    return true;
  }
  WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
  entry.binding = 0;
  entry.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment | WGPUShaderStage_Compute;
  entry.buffer.type = WGPUBufferBindingType_Uniform;
  entry.buffer.hasDynamicOffset = WGPU_TRUE;
  entry.buffer.minBindingSize = 0;

  WGPUBindGroupLayoutDescriptor bgl_desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  bgl_desc.label = to_wgpu_string("triggle_push_uniform_bgl");
  bgl_desc.entryCount = 1;
  bgl_desc.entries = &entry;
  push_bgl = wgpuDeviceCreateBindGroupLayout(device, &bgl_desc);
  if (!push_bgl) {
    return false;
  }

  WGPUBufferDescriptor buf_desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  buf_desc.label = to_wgpu_string("triggle_push_uniform_ring");
  buf_desc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
  buf_desc.size = PUSH_RING_SIZE;
  buf_desc.mappedAtCreation = WGPU_FALSE;
  push_ring_buffer = wgpuDeviceCreateBuffer(device, &buf_desc);
  if (!push_ring_buffer) {
    return false;
  }

  WGPUBindGroupEntry bg_entry = WGPU_BIND_GROUP_ENTRY_INIT;
  bg_entry.binding = 0;
  bg_entry.buffer = push_ring_buffer;
  bg_entry.offset = 0;
  bg_entry.size = PUSH_UNIFORM_ALIGN;

  WGPUBindGroupDescriptor bg_desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  bg_desc.label = to_wgpu_string("triggle_push_uniform_bg");
  bg_desc.layout = push_bgl;
  bg_desc.entryCount = 1;
  bg_desc.entries = &bg_entry;
  push_bg = wgpuDeviceCreateBindGroup(device, &bg_desc);
  return push_bg != nullptr;
}

bool WebGPUDevice::Impl::write_push_uniform(std::span<const std::byte> data, uint32_t& out_dynamic_offset) {
  if (!ensure_push_uniform_resources() || data.empty() || data.size() > MAX_PUSH_UNIFORM_SIZE) {
    return false;
  }
  const uint32_t slot = push_ring_cursor % PUSH_RING_SLOTS;
  ++push_ring_cursor;
  out_dynamic_offset = slot * PUSH_UNIFORM_ALIGN;
  const size_t padded = static_cast<size_t>(align_up_u64(data.size(), UPLOAD_ALIGN));
  if (padded == data.size()) {
    wgpuQueueWriteBuffer(queue, push_ring_buffer, out_dynamic_offset, data.data(), padded);
  } else {
    std::array<std::byte, MAX_PUSH_UNIFORM_SIZE> tmp{};
    std::memcpy(tmp.data(), data.data(), data.size());
    wgpuQueueWriteBuffer(queue, push_ring_buffer, out_dynamic_offset, tmp.data(), padded);
  }
  return true;
}

void WebGPUDevice::Impl::cleanup_active_cmd() {
  if (cmd.render_pass) {
    if (cmd.pass_kind == PassKind::Render) {
      wgpuRenderPassEncoderEnd(cmd.render_pass);
    }
    wgpuRenderPassEncoderRelease(cmd.render_pass);
    cmd.render_pass = nullptr;
  }
  if (cmd.compute_pass) {
    if (cmd.pass_kind == PassKind::Compute) {
      wgpuComputePassEncoderEnd(cmd.compute_pass);
    }
    wgpuComputePassEncoderRelease(cmd.compute_pass);
    cmd.compute_pass = nullptr;
  }
  if (cmd.encoder) {
    wgpuCommandEncoderRelease(cmd.encoder);
    cmd.encoder = nullptr;
  }
  if (cmd.acquired_surface_view) {
    wgpuTextureViewRelease(cmd.acquired_surface_view);
    cmd.acquired_surface_view = nullptr;
  }
  if (cmd.acquired_surface_texture) {
    wgpuTextureRelease(cmd.acquired_surface_texture);
    cmd.acquired_surface_texture = nullptr;
  }
  for (WGPUBuffer buf : cmd.staging_buffers) {
    if (buf) {
      wgpuBufferRelease(buf);
    }
  }
  cmd.staging_buffers.clear();
  cmd.pending_readbacks.clear();
  cmd.acquired_surface = {};
  cmd.swapchain_texture_handle = {};
  cmd.bound_graphics_pipeline = {};
  cmd.bound_compute_pipeline = {};
  cmd.pass_kind = PassKind::None;
  cmd.broken = false;
  cmd.active = false;
}

void WebGPUDevice::Impl::on_fence_work_done(WGPUQueueWorkDoneStatus status, WGPUStringView, void* userdata1, void*) {
  std::unique_ptr<WorkDonePayload> payload(static_cast<WorkDonePayload*>(userdata1));
  if (!payload) {
    return;
  }
  if (payload->fence_state) {
    payload->fence_state->signaled = true;
  }
  for (std::shared_ptr<ReadbackState>& rb : payload->readbacks) {
    if (!rb || rb->destroyed || !rb->buffer) {
      continue;
    }
    if (status != WGPUQueueWorkDoneStatus_Success) {
      rb->failed = true;
      continue;
    }
    rb->map_requested = true;
    auto* rb_ctx = new std::shared_ptr<ReadbackState>(rb);
    WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowSpontaneous;
    cb.callback = Impl::on_user_readback_mapped;
    cb.userdata1 = rb_ctx;
    wgpuBufferMapAsync(rb->buffer, WGPUMapMode_Read, 0, rb->size, cb);
  }
}

void WebGPUDevice::Impl::on_user_readback_mapped(WGPUMapAsyncStatus status, WGPUStringView, void* userdata1, void*) {
  std::unique_ptr<std::shared_ptr<ReadbackState>> guard(static_cast<std::shared_ptr<ReadbackState>*>(userdata1));
  if (!guard || !*guard) {
    return;
  }
  std::shared_ptr<ReadbackState>& rb = *guard;
  if (rb->destroyed) {
    return;
  }
  if (status == WGPUMapAsyncStatus_Success) {
    rb->mapped_ready = true;
  } else {
    rb->failed = true;
  }
}

SwapchainImage WebGPUDevice::Impl::WebGPUCommandBuffer::acquire_swapchain(Surface surface) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::None || impl_.cmd.broken) {
    return {};
  }
  SurfaceData* surf = impl_.surfaces.get(surface);
  if (!surf || surf->zero_size || surf->width == 0 || surf->height == 0 || impl_.cmd.acquired_surface) {
    return {};
  }

  WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
  wgpuSurfaceGetCurrentTexture(surf->surface, &surface_texture);
  if (surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
    surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
    return {};
  }
  WGPUTexture attachment = surface_texture.texture;
  impl_.cmd.acquired_surface_texture = attachment;

  WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  view_desc.label = to_wgpu_string("triggle_swapchain_view");
  view_desc.format = wgpuTextureGetFormat(attachment);
  view_desc.dimension = WGPUTextureViewDimension_2D;
  view_desc.mipLevelCount = 1;
  view_desc.arrayLayerCount = 1;
  view_desc.aspect = WGPUTextureAspect_All;
  impl_.cmd.acquired_surface_view = wgpuTextureCreateView(attachment, &view_desc);
  if (!impl_.cmd.acquired_surface_view) {
    wgpuTextureRelease(impl_.cmd.acquired_surface_texture);
    impl_.cmd.acquired_surface_texture = nullptr;
    return {};
  }

  impl_.swapchain_generation =
    impl_.swapchain_generation == 0xffffu ? 1 : static_cast<uint16_t>(impl_.swapchain_generation + 1);
  impl_.cmd.acquired_surface = surface;
  impl_.cmd.swapchain_texture_handle = Texture{
    (static_cast<uint32_t>(impl_.swapchain_generation) << 16u) | SWAPCHAIN_TEXTURE_BIT,
  };

  return SwapchainImage{
    .texture = impl_.cmd.swapchain_texture_handle,
    .width = surf->width,
    .height = surf->height,
    .format = wgpu_format_to_rhi(surf->native_format),
  };
}

CopyPass* WebGPUDevice::Impl::WebGPUCommandBuffer::begin_copy_pass() {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::None || impl_.cmd.broken) {
    impl_.cmd.broken = true;
    return nullptr;
  }
  impl_.cmd.pass_kind = PassKind::Copy;
  return &impl_.copy_pass;
}

RenderPass* WebGPUDevice::Impl::WebGPUCommandBuffer::begin_render_pass(const RenderPassDesc& desc) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::None || impl_.cmd.broken) {
    impl_.cmd.broken = true;
    return nullptr;
  }
  if (desc.color_attachments.empty() && !desc.depth_attachment.texture) {
    impl_.cmd.broken = true;
    return nullptr;
  }

  std::vector<WGPURenderPassColorAttachment> color_atts;
  color_atts.reserve(desc.color_attachments.size());
  for (const ColorAttachment& att : desc.color_attachments) {
    WGPUTextureView view = nullptr;
    if (att.texture == impl_.cmd.swapchain_texture_handle && impl_.cmd.acquired_surface_view != nullptr) {
      view = impl_.cmd.acquired_surface_view;
    } else if (TextureData* tex = impl_.textures.get(att.texture)) {
      view = tex->view;
    }
    if (!view) {
      impl_.cmd.broken = true;
      return nullptr;
    }
    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = view;
    color.loadOp = load_op_to_wgpu(att.load_op);
    color.storeOp = store_op_to_wgpu(att.store_op);
    color.clearValue = {
      static_cast<double>(att.clear_color[0]),
      static_cast<double>(att.clear_color[1]),
      static_cast<double>(att.clear_color[2]),
      static_cast<double>(att.clear_color[3]),
    };
    color_atts.push_back(color);
  }

  WGPURenderPassDepthStencilAttachment depth_att = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
  bool has_depth = false;
  if (desc.depth_attachment.texture) {
    TextureData* dtex = impl_.textures.get(desc.depth_attachment.texture);
    if (!dtex || !dtex->view) {
      impl_.cmd.broken = true;
      return nullptr;
    }
    depth_att.view = dtex->view;
    depth_att.depthLoadOp = load_op_to_wgpu(desc.depth_attachment.depth_load_op);
    depth_att.depthStoreOp = store_op_to_wgpu(desc.depth_attachment.depth_store_op);
    depth_att.depthClearValue = desc.depth_attachment.clear_depth;
    if (dtex->format == Format::D24_S8) {
      depth_att.stencilLoadOp = load_op_to_wgpu(desc.depth_attachment.stencil_load_op);
      depth_att.stencilStoreOp = store_op_to_wgpu(desc.depth_attachment.stencil_store_op);
      depth_att.stencilClearValue = desc.depth_attachment.clear_stencil;
    }
    has_depth = true;
  }

  WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  pass_desc.colorAttachmentCount = color_atts.size();
  pass_desc.colorAttachments = color_atts.empty() ? nullptr : color_atts.data();
  pass_desc.depthStencilAttachment = has_depth ? &depth_att : nullptr;
  impl_.cmd.render_pass = wgpuCommandEncoderBeginRenderPass(impl_.cmd.encoder, &pass_desc);
  if (!impl_.cmd.render_pass) {
    impl_.cmd.broken = true;
    return nullptr;
  }
  impl_.cmd.pass_kind = PassKind::Render;
  impl_.cmd.bound_graphics_pipeline = {};
  return &impl_.render_pass;
}

ComputePass* WebGPUDevice::Impl::WebGPUCommandBuffer::begin_compute_pass() {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::None || impl_.cmd.broken) {
    impl_.cmd.broken = true;
    return nullptr;
  }
  WGPUComputePassDescriptor desc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
  impl_.cmd.compute_pass = wgpuCommandEncoderBeginComputePass(impl_.cmd.encoder, &desc);
  if (!impl_.cmd.compute_pass) {
    impl_.cmd.broken = true;
    return nullptr;
  }
  impl_.cmd.pass_kind = PassKind::Compute;
  impl_.cmd.bound_compute_pipeline = {};
  return &impl_.compute_pass;
}

void WebGPUDevice::Impl::WebGPUCopyPass::upload_buffer(Buffer dst, uint64_t dst_offset,
  std::span<const std::byte> data) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy || impl_.cmd.broken) {
    return;
  }
  BufferData* dst_buf = impl_.buffers.get(dst);
  if (!dst_buf || !has_flag(dst_buf->usage, BufferUsage::CopyDst) || dst_offset > dst_buf->size ||
    data.size() > dst_buf->size - dst_offset) {
    impl_.cmd.broken = true;
    return;
  }
  if (data.empty()) {
    return;
  }
  const uint64_t padded = align_up_u64(data.size(), UPLOAD_ALIGN);
  WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  desc.usage = WGPUBufferUsage_CopySrc;
  desc.size = padded;
  desc.mappedAtCreation = WGPU_TRUE;
  WGPUBuffer staging = wgpuDeviceCreateBuffer(impl_.device, &desc);
  if (!staging) {
    impl_.cmd.broken = true;
    return;
  }
  void* mapped = wgpuBufferGetMappedRange(staging, 0, padded);
  if (!mapped) {
    wgpuBufferRelease(staging);
    impl_.cmd.broken = true;
    return;
  }
  std::memset(mapped, 0, padded);
  std::memcpy(mapped, data.data(), data.size());
  wgpuBufferUnmap(staging);
  wgpuCommandEncoderCopyBufferToBuffer(impl_.cmd.encoder, staging, 0, dst_buf->buffer, dst_offset, padded);
  impl_.cmd.staging_buffers.push_back(staging);
}

void WebGPUDevice::Impl::WebGPUCopyPass::upload_texture(Texture dst, const TextureRegion& region,
  std::span<const std::byte> data, uint32_t src_row_pitch) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy || impl_.cmd.broken) {
    return;
  }
  TextureData* tex = impl_.textures.get(dst);
  if (!tex || !has_flag(tex->usage, TextureUsage::CopyDst) || region.width == 0 || region.height == 0 ||
    region.depth == 0) {
    impl_.cmd.broken = true;
    return;
  }
  const uint32_t bpp = bytes_per_pixel(tex->format);
  if (bpp == 0) {
    impl_.cmd.broken = true;
    return;
  }
  const uint32_t tight_row = region.width * bpp;
  const uint32_t src_pitch = src_row_pitch == 0 ? tight_row : src_row_pitch;
  const uint32_t dst_pitch = align_up_u32(tight_row, TEXTURE_ROW_ALIGN);
  const uint64_t staging_size = static_cast<uint64_t>(dst_pitch) * region.height * region.depth;
  if (src_pitch < tight_row ||
    data.size() < static_cast<uint64_t>(src_pitch) * (static_cast<uint64_t>(region.height) * region.depth - 1) + tight_row) {
    impl_.cmd.broken = true;
    return;
  }

  WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  desc.usage = WGPUBufferUsage_CopySrc;
  desc.size = staging_size;
  desc.mappedAtCreation = WGPU_TRUE;
  WGPUBuffer staging = wgpuDeviceCreateBuffer(impl_.device, &desc);
  if (!staging) {
    impl_.cmd.broken = true;
    return;
  }
  void* mapped = wgpuBufferGetMappedRange(staging, 0, staging_size);
  if (!mapped) {
    wgpuBufferRelease(staging);
    impl_.cmd.broken = true;
    return;
  }
  auto* dst_bytes = static_cast<std::byte*>(mapped);
  const uint64_t total_rows = static_cast<uint64_t>(region.height) * region.depth;
  for (uint64_t r = 0; r < total_rows; ++r) {
    std::memcpy(dst_bytes + r * dst_pitch, data.data() + r * src_pitch, tight_row);
  }
  wgpuBufferUnmap(staging);

  WGPUTexelCopyBufferInfo src_info = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
  src_info.buffer = staging;
  src_info.layout.offset = 0;
  src_info.layout.bytesPerRow = dst_pitch;
  src_info.layout.rowsPerImage = region.height;

  WGPUTexelCopyTextureInfo dst_info = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  dst_info.texture = tex->texture;
  dst_info.mipLevel = region.mip_level;
  dst_info.origin = {region.x, region.y, region.z + region.array_layer};
  dst_info.aspect = WGPUTextureAspect_All;

  WGPUExtent3D extent{region.width, region.height, region.depth};
  wgpuCommandEncoderCopyBufferToTexture(impl_.cmd.encoder, &src_info, &dst_info, &extent);
  impl_.cmd.staging_buffers.push_back(staging);
}

void WebGPUDevice::Impl::WebGPUCopyPass::copy_buffer(Buffer src, uint64_t src_offset, Buffer dst, uint64_t dst_offset,
  uint64_t size) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy || impl_.cmd.broken) {
    return;
  }
  BufferData* src_buf = impl_.buffers.get(src);
  BufferData* dst_buf = impl_.buffers.get(dst);
  if (!src_buf || !dst_buf || !has_flag(src_buf->usage, BufferUsage::CopySrc) ||
    !has_flag(dst_buf->usage, BufferUsage::CopyDst) || src_offset > src_buf->size || size > src_buf->size - src_offset ||
    dst_offset > dst_buf->size || size > dst_buf->size - dst_offset) {
    impl_.cmd.broken = true;
    return;
  }
  if (size == 0) {
    return;
  }
  wgpuCommandEncoderCopyBufferToBuffer(impl_.cmd.encoder, src_buf->buffer, src_offset, dst_buf->buffer, dst_offset,
    align_up_u64(size, UPLOAD_ALIGN));
}

void WebGPUDevice::Impl::WebGPUCopyPass::copy_texture_to_buffer(Texture src, const TextureRegion& region, Buffer dst,
  uint64_t dst_offset, uint32_t dst_row_pitch) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy || impl_.cmd.broken) {
    return;
  }
  TextureData* tex = impl_.textures.get(src);
  BufferData* dst_buf = impl_.buffers.get(dst);
  if (!tex || !has_flag(tex->usage, TextureUsage::CopySrc) || !dst_buf ||
    !has_flag(dst_buf->usage, BufferUsage::CopyDst) || region.width == 0 || region.height == 0 || region.depth == 0 ||
    region.mip_level >= tex->mip_levels) {
    impl_.cmd.broken = true;
    return;
  }
  const uint32_t bpp = bytes_per_pixel(tex->format);
  if (bpp == 0) {
    impl_.cmd.broken = true;
    return;
  }
  const uint32_t tight_row = region.width * bpp;
  const uint32_t row_pitch = dst_row_pitch == 0 ? align_up_u32(tight_row, TEXTURE_ROW_ALIGN) : dst_row_pitch;
  if (row_pitch < tight_row || (row_pitch % TEXTURE_ROW_ALIGN) != 0) {
    impl_.cmd.broken = true;
    return;
  }
  const uint64_t total_rows = static_cast<uint64_t>(region.height) * region.depth;
  const uint64_t required_bytes = static_cast<uint64_t>(row_pitch) * (total_rows - 1u) + tight_row;
  if (dst_offset > dst_buf->size || required_bytes > dst_buf->size - dst_offset) {
    impl_.cmd.broken = true;
    return;
  }

  WGPUTexelCopyTextureInfo src_info = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  src_info.texture = tex->texture;
  src_info.mipLevel = region.mip_level;
  src_info.origin = {region.x, region.y, region.z + region.array_layer};
  src_info.aspect = WGPUTextureAspect_All;

  WGPUTexelCopyBufferInfo dst_info = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
  dst_info.buffer = dst_buf->buffer;
  dst_info.layout.offset = dst_offset;
  dst_info.layout.bytesPerRow = row_pitch;
  dst_info.layout.rowsPerImage = region.height;

  WGPUExtent3D extent{region.width, region.height, region.depth};
  wgpuCommandEncoderCopyTextureToBuffer(impl_.cmd.encoder, &src_info, &dst_info, &extent);
}

Readback WebGPUDevice::Impl::WebGPUCopyPass::readback_buffer(Buffer src, uint64_t src_offset, uint64_t size) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy || impl_.cmd.broken) {
    return {};
  }
  BufferData* src_buf = impl_.buffers.get(src);
  if (!src_buf || !has_flag(src_buf->usage, BufferUsage::CopySrc) || size == 0 || src_offset > src_buf->size ||
    size > src_buf->size - src_offset) {
    impl_.cmd.broken = true;
    return {};
  }
  const uint64_t padded = align_up_u64(size, UPLOAD_ALIGN);
  WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
  desc.size = padded;
  desc.mappedAtCreation = WGPU_FALSE;
  WGPUBuffer rb_buf = wgpuDeviceCreateBuffer(impl_.device, &desc);
  if (!rb_buf) {
    impl_.cmd.broken = true;
    return {};
  }
  wgpuCommandEncoderCopyBufferToBuffer(impl_.cmd.encoder, src_buf->buffer, src_offset, rb_buf, 0, padded);

  auto state = std::make_shared<ReadbackState>();
  state->buffer = rb_buf;
  state->size = size;
  const Readback handle = impl_.readbacks.allocate(ReadbackData{state});
  if (!handle) {
    wgpuBufferRelease(rb_buf);
    impl_.cmd.broken = true;
    return {};
  }
  impl_.cmd.pending_readbacks.push_back(state);
  return handle;
}

void WebGPUDevice::Impl::WebGPUCopyPass::end() {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Copy) {
    impl_.cmd.broken = true;
    return;
  }
  impl_.cmd.pass_kind = PassKind::None;
}

void WebGPUDevice::Impl::WebGPURenderPass::bind_pipeline(GraphicsPipeline pipeline) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines.get(pipeline);
  if (!gp) {
    impl_.cmd.broken = true;
    return;
  }
  impl_.cmd.bound_graphics_pipeline = pipeline;
  wgpuRenderPassEncoderSetPipeline(impl_.cmd.render_pass, gp->pipeline);
}

void WebGPUDevice::Impl::WebGPURenderPass::bind_group(uint32_t set, BindGroup group,
  std::span<const uint32_t> dynamic_offsets) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines.get(impl_.cmd.bound_graphics_pipeline);
  BindGroupData* bg = impl_.bind_groups.get(group);
  if (!gp || !bg || set >= gp->bind_group_count || dynamic_offsets.size() != bg->dynamic_offset_count) {
    impl_.cmd.broken = true;
    return;
  }
  wgpuRenderPassEncoderSetBindGroup(impl_.cmd.render_pass, set, bg->group, dynamic_offsets.size(),
    dynamic_offsets.empty() ? nullptr : dynamic_offsets.data());
}

void WebGPUDevice::Impl::WebGPURenderPass::push_uniform(std::span<const std::byte> data) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  GraphicsPipelineData* gp = impl_.graphics_pipelines.get(impl_.cmd.bound_graphics_pipeline);
  if (!gp || gp->push_uniform_size == 0 || data.empty() || data.size() > gp->push_uniform_size) {
    impl_.cmd.broken = true;
    return;
  }
  uint32_t dynamic_offset = 0;
  if (!impl_.write_push_uniform(data, dynamic_offset)) {
    impl_.cmd.broken = true;
    return;
  }
  wgpuRenderPassEncoderSetBindGroup(impl_.cmd.render_pass, MAX_BIND_GROUPS - 1, impl_.push_bg, 1, &dynamic_offset);
}

void WebGPUDevice::Impl::WebGPURenderPass::bind_vertex_buffer(uint32_t slot, Buffer buffer, uint64_t offset) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  BufferData* buf = impl_.buffers.get(buffer);
  if (!buf || !has_flag(buf->usage, BufferUsage::Vertex) || offset > buf->aligned_size) {
    impl_.cmd.broken = true;
    return;
  }
  wgpuRenderPassEncoderSetVertexBuffer(impl_.cmd.render_pass, slot, buf->buffer, offset, buf->aligned_size - offset);
}

void WebGPUDevice::Impl::WebGPURenderPass::bind_index_buffer(Buffer buffer, IndexType type, uint64_t offset) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  BufferData* buf = impl_.buffers.get(buffer);
  if (!buf || !has_flag(buf->usage, BufferUsage::Index) || offset > buf->aligned_size) {
    impl_.cmd.broken = true;
    return;
  }
  const WGPUIndexFormat fmt = type == IndexType::Uint32 ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16;
  wgpuRenderPassEncoderSetIndexBuffer(impl_.cmd.render_pass, buf->buffer, fmt, offset, buf->aligned_size - offset);
}

void WebGPUDevice::Impl::WebGPURenderPass::set_viewport(float x, float y, float width, float height, float min_depth,
  float max_depth) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  wgpuRenderPassEncoderSetViewport(impl_.cmd.render_pass, x, y, width, height, min_depth, max_depth);
}

void WebGPUDevice::Impl::WebGPURenderPass::set_scissor(int32_t x, int32_t y, uint32_t width, uint32_t height) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  wgpuRenderPassEncoderSetScissorRect(impl_.cmd.render_pass, static_cast<uint32_t>(std::max(0, x)),
    static_cast<uint32_t>(std::max(0, y)), width, height);
}

void WebGPUDevice::Impl::WebGPURenderPass::draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
  uint32_t first_instance) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  wgpuRenderPassEncoderDraw(impl_.cmd.render_pass, vertex_count, instance_count, first_vertex, first_instance);
}

void WebGPUDevice::Impl::WebGPURenderPass::draw_indexed(uint32_t index_count, uint32_t instance_count,
  uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render || impl_.cmd.broken) {
    return;
  }
  wgpuRenderPassEncoderDrawIndexed(impl_.cmd.render_pass, index_count, instance_count, first_index, vertex_offset,
    first_instance);
}

void WebGPUDevice::Impl::WebGPURenderPass::end() {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Render) {
    impl_.cmd.broken = true;
    return;
  }
  if (impl_.cmd.render_pass) {
    wgpuRenderPassEncoderEnd(impl_.cmd.render_pass);
    wgpuRenderPassEncoderRelease(impl_.cmd.render_pass);
    impl_.cmd.render_pass = nullptr;
  }
  impl_.cmd.pass_kind = PassKind::None;
}

void WebGPUDevice::Impl::WebGPUComputePass::bind_pipeline(ComputePipeline pipeline) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Compute || impl_.cmd.broken) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines.get(pipeline);
  if (!cp) {
    impl_.cmd.broken = true;
    return;
  }
  impl_.cmd.bound_compute_pipeline = pipeline;
  wgpuComputePassEncoderSetPipeline(impl_.cmd.compute_pass, cp->pipeline);
}

void WebGPUDevice::Impl::WebGPUComputePass::bind_group(uint32_t set, BindGroup group,
  std::span<const uint32_t> dynamic_offsets) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Compute || impl_.cmd.broken) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines.get(impl_.cmd.bound_compute_pipeline);
  BindGroupData* bg = impl_.bind_groups.get(group);
  if (!cp || !bg || set >= cp->bind_group_count || dynamic_offsets.size() != bg->dynamic_offset_count) {
    impl_.cmd.broken = true;
    return;
  }
  wgpuComputePassEncoderSetBindGroup(impl_.cmd.compute_pass, set, bg->group, dynamic_offsets.size(),
    dynamic_offsets.empty() ? nullptr : dynamic_offsets.data());
}

void WebGPUDevice::Impl::WebGPUComputePass::push_uniform(std::span<const std::byte> data) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Compute || impl_.cmd.broken) {
    return;
  }
  ComputePipelineData* cp = impl_.compute_pipelines.get(impl_.cmd.bound_compute_pipeline);
  if (!cp || cp->push_uniform_size == 0 || data.empty() || data.size() > cp->push_uniform_size) {
    impl_.cmd.broken = true;
    return;
  }
  uint32_t dynamic_offset = 0;
  if (!impl_.write_push_uniform(data, dynamic_offset)) {
    impl_.cmd.broken = true;
    return;
  }
  wgpuComputePassEncoderSetBindGroup(impl_.cmd.compute_pass, MAX_BIND_GROUPS - 1, impl_.push_bg, 1, &dynamic_offset);
}

void WebGPUDevice::Impl::WebGPUComputePass::dispatch(uint32_t groups_x, uint32_t groups_y, uint32_t groups_z) {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Compute || impl_.cmd.broken) {
    return;
  }
  wgpuComputePassEncoderDispatchWorkgroups(impl_.cmd.compute_pass, groups_x, groups_y, groups_z);
}

void WebGPUDevice::Impl::WebGPUComputePass::end() {
  if (!impl_.cmd.active || impl_.cmd.pass_kind != PassKind::Compute) {
    impl_.cmd.broken = true;
    return;
  }
  if (impl_.cmd.compute_pass) {
    wgpuComputePassEncoderEnd(impl_.cmd.compute_pass);
    wgpuComputePassEncoderRelease(impl_.cmd.compute_pass);
    impl_.cmd.compute_pass = nullptr;
  }
  impl_.cmd.pass_kind = PassKind::None;
}

CommandBuffer* WebGPUDevice::acquire_command_buffer() {
  if (!impl_->device || impl_->cmd.active) {
    return nullptr;
  }
  WGPUCommandEncoderDescriptor desc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
  desc.label = to_wgpu_string("triggle_encoder");
  impl_->cmd.encoder = wgpuDeviceCreateCommandEncoder(impl_->device, &desc);
  if (!impl_->cmd.encoder) {
    return nullptr;
  }
  impl_->cmd.active = true;
  impl_->cmd.broken = false;
  impl_->cmd.pass_kind = Impl::PassKind::None;
  return &impl_->command_buffer;
}

Fence WebGPUDevice::submit(CommandBuffer* cmd) {
  if (cmd != &impl_->command_buffer || !impl_->cmd.active || impl_->cmd.pass_kind != Impl::PassKind::None) {
    return {};
  }
  if (impl_->cmd.broken) {
    impl_->cleanup_active_cmd();
    return {};
  }

  WGPUCommandBufferDescriptor cmd_desc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
  cmd_desc.label = to_wgpu_string("triggle_command_buffer");
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(impl_->cmd.encoder, &cmd_desc);
  wgpuCommandEncoderRelease(impl_->cmd.encoder);
  impl_->cmd.encoder = nullptr;

  auto fence_state = std::make_shared<Impl::FenceState>();
  std::vector<std::shared_ptr<Impl::ReadbackState>> submitted_readbacks = std::move(impl_->cmd.pending_readbacks);
  impl_->cmd.pending_readbacks.clear();
  for (std::shared_ptr<Impl::ReadbackState>& rb : submitted_readbacks) {
    if (rb) {
      rb->submitted = true;
    }
  }

  impl_->cleanup_active_cmd();

  if (!commands) {
    return {};
  }

  wgpuQueueSubmit(impl_->queue, 1, &commands);
  wgpuCommandBufferRelease(commands);

  auto* payload = new Impl::WorkDonePayload{fence_state, std::move(submitted_readbacks)};
  WGPUQueueWorkDoneCallbackInfo work_cb = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
  work_cb.mode = WGPUCallbackMode_AllowSpontaneous;
  work_cb.callback = Impl::on_fence_work_done;
  work_cb.userdata1 = payload;
  wgpuQueueOnSubmittedWorkDone(impl_->queue, work_cb);

  return impl_->fences.allocate(Impl::FenceData{std::move(fence_state)});
}

Error WebGPUDevice::cancel(CommandBuffer* cmd) {
  if (cmd != &impl_->command_buffer || !impl_->cmd.active || impl_->cmd.pass_kind != Impl::PassKind::None) {
    return Error::BadState;
  }
  for (std::shared_ptr<Impl::ReadbackState>& rb : impl_->cmd.pending_readbacks) {
    if (rb) {
      rb->destroyed = true;
      if (rb->buffer) {
        wgpuBufferRelease(rb->buffer);
        rb->buffer = nullptr;
      }
    }
  }
  impl_->cleanup_active_cmd();
  return Error::Ok;
}

bool WebGPUDevice::is_signaled(Fence fence) const {
  const Impl::FenceData* data = impl_->fences.get(fence);
  return data != nullptr && data->state && data->state->signaled;
}

void WebGPUDevice::release(Fence fence) {
  Impl::FenceData data{};
  (void)impl_->fences.remove(fence, data);
}

ReadbackStatus WebGPUDevice::poll_readback(Readback readback, ReadbackFn on_data) {
  Impl::ReadbackData* data = impl_->readbacks.get(readback);
  if (!data || !data->state || !data->state->submitted) {
    return ReadbackStatus::BadHandle;
  }
  if (!data->state->mapped_ready && !data->state->failed) {
    return ReadbackStatus::Pending;
  }
  std::shared_ptr<Impl::ReadbackState> state = data->state;
  auto retire = [&]() {
    state->destroyed = true;
    if (state->buffer) {
      wgpuBufferRelease(state->buffer);
      state->buffer = nullptr;
    }
    Impl::ReadbackData removed{};
    (void)impl_->readbacks.remove(readback, removed);
  };
  if (state->failed || !state->buffer) {
    retire();
    return ReadbackStatus::Failed;
  }
  const void* mapped = wgpuBufferGetConstMappedRange(state->buffer, 0, state->size);
  if (!mapped) {
    wgpuBufferUnmap(state->buffer);
    retire();
    return ReadbackStatus::Failed;
  }
  if (on_data) {
    on_data(std::span<const std::byte>(static_cast<const std::byte*>(mapped), static_cast<size_t>(state->size)));
  }
  if (state->buffer) {
    wgpuBufferUnmap(state->buffer);
  }
  retire();
  return ReadbackStatus::Ready;
}

} // namespace rhi::webgpu
