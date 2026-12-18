#include "rhi/webgpu/webgpu_device_impl.h"
#include "rhi/webgpu/webgpu_translate.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <string>
#include <vector>

namespace rhi::webgpu {

void WebGPUDevice::Impl::configure_surface(SurfaceData& surf) {
  if (!device || !surf.surface || surf.native_format == WGPUTextureFormat_Undefined) {
    return;
  }

  WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
  config.device = device;
  config.format = surf.native_format;
  config.usage = WGPUTextureUsage_RenderAttachment;
  config.width = surf.width;
  config.height = surf.height;
  config.presentMode = WGPUPresentMode_Fifo;
  config.alphaMode = WGPUCompositeAlphaMode_Auto;
  wgpuSurfaceConfigure(surf.surface, &config);
}

bool WebGPUDevice::Impl::ensure_empty_bind_group_layout() {
  if (empty_bgl != nullptr) {
    return true;
  }
  WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  desc.label = to_wgpu_string("triggle_empty_bgl");
  desc.entryCount = 0;
  desc.entries = nullptr;
  empty_bgl = wgpuDeviceCreateBindGroupLayout(device, &desc);
  return empty_bgl != nullptr;
}

Surface WebGPUDevice::create_surface(SDL_Window* window) {
  if (!impl_->instance || !impl_->adapter || !impl_->device) {
    return {};
  }
  uint32_t width = 800;
  uint32_t height = 600;
  if (window) {
    int w = 0;
    int h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h) && w > 0 && h > 0) {
      width = static_cast<uint32_t>(w);
      height = static_cast<uint32_t>(h);
    }
  }
  WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas_source =
    WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
  canvas_source.selector = to_wgpu_string("#canvas");
  WGPUSurfaceDescriptor surface_desc = WGPU_SURFACE_DESCRIPTOR_INIT;
  surface_desc.nextInChain = &canvas_source.chain;
  WGPUSurface wgpu_surface = wgpuInstanceCreateSurface(impl_->instance, &surface_desc);
  if (!wgpu_surface) {
    return {};
  }
  WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
  wgpuSurfaceGetCapabilities(wgpu_surface, impl_->adapter, &caps);
  if (caps.formatCount == 0) {
    wgpuSurfaceCapabilitiesFreeMembers(caps);
    wgpuSurfaceRelease(wgpu_surface);
    return {};
  }
  const WGPUTextureFormat native_format = caps.formats[0];
  wgpuSurfaceCapabilitiesFreeMembers(caps);

  Impl::SurfaceData data{};
  data.surface = wgpu_surface;
  data.native_format = native_format;
  data.width = width;
  data.height = height;
  const Surface handle = impl_->surfaces.allocate(std::move(data));
  if (!handle) {
    wgpuSurfaceRelease(wgpu_surface);
    return {};
  }
  impl_->configure_surface(*impl_->surfaces.get(handle));
  return handle;
}

Error WebGPUDevice::resize_surface(Surface surface, uint32_t width, uint32_t height) {
  Impl::SurfaceData* surf = impl_->surfaces.get(surface);
  if (!surf) {
    return Error::BadHandle;
  }
  if (width == 0 || height == 0) {
    surf->zero_size = true;
    return Error::Ok;
  }
  surf->width = width;
  surf->height = height;
  surf->zero_size = false;
  impl_->configure_surface(*surf);
  return Error::Ok;
}

Format WebGPUDevice::surface_format(Surface surface) const {
  const Impl::SurfaceData* surf = impl_->surfaces.get(surface);
  if (!surf) {
    return Format::Undefined;
  }
  return wgpu_format_to_rhi(surf->native_format);
}

void WebGPUDevice::destroy(Surface surface) {
  Impl::SurfaceData surf{};
  if (!impl_->surfaces.remove(surface, surf)) {
    return;
  }
  if (surf.surface) {
    wgpuSurfaceUnconfigure(surf.surface);
    wgpuSurfaceRelease(surf.surface);
    surf.surface = nullptr;
  }
}

Buffer WebGPUDevice::create_buffer(const BufferDesc& desc) {
  if (!impl_->device || desc.size == 0 || desc.usage == BufferUsage::None) {
    return {};
  }
  const WGPUBufferUsage usage = buffer_usage_to_wgpu(desc.usage);
  if (usage == WGPUBufferUsage_None) {
    return {};
  }
  const uint64_t aligned = align_up_u64(desc.size, UPLOAD_ALIGN);
  WGPUBufferDescriptor buffer_desc = WGPU_BUFFER_DESCRIPTOR_INIT;
  buffer_desc.label = to_wgpu_string(desc.debug_name);
  buffer_desc.usage = usage;
  buffer_desc.size = aligned;
  buffer_desc.mappedAtCreation = WGPU_FALSE;
  WGPUBuffer buf = wgpuDeviceCreateBuffer(impl_->device, &buffer_desc);
  if (!buf) {
    return {};
  }
  Impl::BufferData data{};
  data.buffer = buf;
  data.size = desc.size;
  data.aligned_size = aligned;
  data.usage = desc.usage;
  const Buffer handle = impl_->buffers.allocate(std::move(data));
  if (!handle) {
    wgpuBufferRelease(buf);
  }
  return handle;
}

Texture WebGPUDevice::create_texture(const TextureDesc& desc) {
  if (!impl_->device || desc.format == Format::Undefined || desc.width == 0 || desc.height == 0 ||
    desc.depth_or_layers == 0 || desc.mip_levels == 0 || desc.sample_count != 1 || desc.usage == TextureUsage::None) {
    return {};
  }
  const WGPUTextureFormat wgpu_fmt = rhi_format_to_wgpu(desc.format);
  if (wgpu_fmt == WGPUTextureFormat_Undefined) {
    return {};
  }

  WGPUTextureDescriptor tex_desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
  tex_desc.label = to_wgpu_string(desc.debug_name);
  tex_desc.usage = texture_usage_to_wgpu(desc.usage);
  tex_desc.dimension = texture_dim_to_wgpu(desc.dimension);
  tex_desc.size = {desc.width, desc.height, desc.depth_or_layers};
  tex_desc.format = wgpu_fmt;
  tex_desc.mipLevelCount = desc.mip_levels;
  tex_desc.sampleCount = desc.sample_count;
  WGPUTexture texture = wgpuDeviceCreateTexture(impl_->device, &tex_desc);
  if (!texture) {
    return {};
  }

  WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  view_desc.format = wgpu_fmt;
  view_desc.dimension = texture_view_dim_to_wgpu(desc.dimension);
  view_desc.mipLevelCount = desc.mip_levels;
  view_desc.arrayLayerCount = desc.dimension == TextureDimension::D3 ? 1u : desc.depth_or_layers;
  view_desc.aspect = WGPUTextureAspect_All;
  WGPUTextureView view = wgpuTextureCreateView(texture, &view_desc);
  if (!view) {
    wgpuTextureRelease(texture);
    return {};
  }

  Impl::TextureData data{};
  data.texture = texture;
  data.view = view;
  data.format = desc.format;
  data.width = desc.width;
  data.height = desc.height;
  data.depth_or_layers = desc.depth_or_layers;
  data.mip_levels = desc.mip_levels;
  data.usage = desc.usage;
  const Texture handle = impl_->textures.allocate(std::move(data));
  if (!handle) {
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(texture);
  }
  return handle;
}

Sampler WebGPUDevice::create_sampler(const SamplerDesc& desc) {
  if (!impl_->device) {
    return {};
  }
  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.addressModeU = address_mode_to_wgpu(desc.address_u);
  sd.addressModeV = address_mode_to_wgpu(desc.address_v);
  sd.addressModeW = address_mode_to_wgpu(desc.address_w);
  sd.magFilter = filter_to_wgpu(desc.mag_filter);
  sd.minFilter = filter_to_wgpu(desc.min_filter);
  sd.mipmapFilter = mipmap_mode_to_wgpu(desc.mipmap_mode);
  sd.lodMinClamp = desc.min_lod;
  sd.lodMaxClamp = desc.mipmap_mode == MipmapMode::None ? 0.0f : desc.max_lod;
  sd.compare = desc.compare_enable ? compare_op_to_wgpu(desc.compare_op) : WGPUCompareFunction_Undefined;
  sd.maxAnisotropy = static_cast<uint16_t>(std::max(1.0f, desc.max_anisotropy));
  WGPUSampler sampler = wgpuDeviceCreateSampler(impl_->device, &sd);
  if (!sampler) {
    return {};
  }
  const Sampler handle = impl_->samplers.allocate(Impl::SamplerData{sampler});
  if (!handle) {
    wgpuSamplerRelease(sampler);
  }
  return handle;
}

Shader WebGPUDevice::create_shader(const ShaderDesc& desc) {
  if (!impl_->device || desc.code.empty() || is_spirv_binary(desc.code)) {
    return {};
  }
  const std::string source(reinterpret_cast<const char*>(desc.code.data()), desc.code.size());
  WGPUShaderSourceWGSL wgsl_source = WGPU_SHADER_SOURCE_WGSL_INIT;
  wgsl_source.code = {source.data(), source.size()};
  WGPUShaderModuleDescriptor module_desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  module_desc.label = to_wgpu_string("triggle_shader");
  module_desc.nextInChain = &wgsl_source.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(impl_->device, &module_desc);
  if (!module) {
    return {};
  }
  const Shader handle = impl_->shaders.allocate(Impl::ShaderData{module});
  if (!handle) {
    wgpuShaderModuleRelease(module);
  }
  return handle;
}

BindGroupLayout WebGPUDevice::create_bind_group_layout(const BindGroupLayoutDesc& desc) {
  if (!impl_->device) {
    return {};
  }
  std::vector<WGPUBindGroupLayoutEntry> entries;
  entries.reserve(desc.entries.size());
  uint32_t dynamic_count = 0;

  for (const BindingDesc& b : desc.entries) {
    if (b.visibility == ShaderStage::None) {
      return {};
    }
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = b.binding;
    e.visibility = shader_stage_to_wgpu(b.visibility);
    switch (b.type) {
    case BindingType::UniformBuffer:
      e.buffer.type = WGPUBufferBindingType_Uniform;
      e.buffer.hasDynamicOffset = WGPU_FALSE;
      break;
    case BindingType::UniformBufferDynamic:
      e.buffer.type = WGPUBufferBindingType_Uniform;
      e.buffer.hasDynamicOffset = WGPU_TRUE;
      ++dynamic_count;
      break;
    case BindingType::StorageBuffer:
      e.buffer.type = WGPUBufferBindingType_Storage;
      break;
    case BindingType::StorageBufferReadOnly:
      e.buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
      break;
    case BindingType::SampledTexture:
      e.texture.sampleType = sample_type_to_wgpu(b.sample_type);
      e.texture.viewDimension = texture_view_dim_to_wgpu(b.texture_dim);
      e.texture.multisampled = WGPU_FALSE;
      break;
    case BindingType::Sampler:
      e.sampler.type = sampler_type_to_wgpu(b.sampler_type);
      break;
    case BindingType::StorageTexture:
      e.storageTexture.access = storage_access_to_wgpu(b.storage_access);
      e.storageTexture.format = rhi_format_to_wgpu(b.storage_format);
      e.storageTexture.viewDimension = texture_view_dim_to_wgpu(b.texture_dim);
      break;
    }
    entries.push_back(e);
  }

  WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ld.label = to_wgpu_string(desc.debug_name);
  ld.entryCount = entries.size();
  ld.entries = entries.empty() ? nullptr : entries.data();
  WGPUBindGroupLayout layout = wgpuDeviceCreateBindGroupLayout(impl_->device, &ld);
  if (!layout) {
    return {};
  }
  const BindGroupLayout handle = impl_->bind_group_layouts.allocate(Impl::BindGroupLayoutData{layout, dynamic_count});
  if (!handle) {
    wgpuBindGroupLayoutRelease(layout);
  }
  return handle;
}

BindGroup WebGPUDevice::create_bind_group(const BindGroupDesc& desc) {
  if (!impl_->device) {
    return {};
  }
  Impl::BindGroupLayoutData* bgl = impl_->bind_group_layouts.get(desc.layout);
  if (!bgl) {
    return {};
  }
  std::vector<WGPUBindGroupEntry> entries;
  entries.reserve(desc.entries.size());
  for (const BindGroupEntry& e : desc.entries) {
    WGPUBindGroupEntry we = WGPU_BIND_GROUP_ENTRY_INIT;
    we.binding = e.binding;
    if (e.buffer) {
      Impl::BufferData* buf = impl_->buffers.get(e.buffer);
      if (!buf) {
        return {};
      }
      we.buffer = buf->buffer;
      we.offset = e.offset;
      we.size = e.size == 0 ? WGPU_WHOLE_SIZE : e.size;
    } else if (e.texture) {
      Impl::TextureData* tex = impl_->textures.get(e.texture);
      if (!tex) {
        return {};
      }
      we.textureView = tex->view;
    } else if (e.sampler) {
      Impl::SamplerData* sm = impl_->samplers.get(e.sampler);
      if (!sm) {
        return {};
      }
      we.sampler = sm->sampler;
    } else {
      return {};
    }
    entries.push_back(we);
  }

  WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  bgd.label = to_wgpu_string(desc.debug_name);
  bgd.layout = bgl->layout;
  bgd.entryCount = entries.size();
  bgd.entries = entries.empty() ? nullptr : entries.data();
  WGPUBindGroup group = wgpuDeviceCreateBindGroup(impl_->device, &bgd);
  if (!group) {
    return {};
  }
  const BindGroup handle = impl_->bind_groups.allocate(Impl::BindGroupData{group, bgl->dynamic_offset_count});
  if (!handle) {
    wgpuBindGroupRelease(group);
  }
  return handle;
}

GraphicsPipeline WebGPUDevice::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
  if (!impl_->device || desc.sample_count != 1 || desc.push_uniform_size > MAX_PUSH_UNIFORM_SIZE) {
    return {};
  }
  const size_t max_user_groups = desc.push_uniform_size > 0 ? (MAX_BIND_GROUPS - 1) : MAX_BIND_GROUPS;
  if (desc.bind_group_layouts.size() > max_user_groups) {
    return {};
  }
  if (desc.push_uniform_size > 0 && desc.push_uniform_stages == ShaderStage::None) {
    return {};
  }
  if (desc.raster.fill == FillMode::Line) {
    return {};
  }

  Impl::ShaderData* vs = impl_->shaders.get(desc.vertex_shader);
  if (!vs || !desc.vertex_entry || desc.vertex_entry[0] == '\0') {
    return {};
  }
  Impl::ShaderData* fs = nullptr;
  if (desc.fragment_shader) {
    fs = impl_->shaders.get(desc.fragment_shader);
    if (!fs || !desc.fragment_entry || desc.fragment_entry[0] == '\0') {
      return {};
    }
  }

  std::vector<WGPUBindGroupLayout> bgls;
  for (BindGroupLayout bgl_handle : desc.bind_group_layouts) {
    Impl::BindGroupLayoutData* bgl = impl_->bind_group_layouts.get(bgl_handle);
    if (!bgl) {
      return {};
    }
    bgls.push_back(bgl->layout);
  }
  if (desc.push_uniform_size > 0) {
    if (!impl_->ensure_push_uniform_resources() || !impl_->ensure_empty_bind_group_layout()) {
      return {};
    }
    while (bgls.size() < MAX_BIND_GROUPS - 1) {
      bgls.push_back(impl_->empty_bgl);
    }
    bgls.push_back(impl_->push_bgl);
  }

  WGPUPipelineLayoutDescriptor pl_desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pl_desc.label = to_wgpu_string(desc.debug_name);
  pl_desc.bindGroupLayoutCount = bgls.size();
  pl_desc.bindGroupLayouts = bgls.empty() ? nullptr : bgls.data();
  WGPUPipelineLayout pipeline_layout = wgpuDeviceCreatePipelineLayout(impl_->device, &pl_desc);
  if (!pipeline_layout) {
    return {};
  }

  std::vector<std::vector<WGPUVertexAttribute>> attr_storage(desc.vertex_layouts.size());
  std::vector<WGPUVertexBufferLayout> v_layouts(desc.vertex_layouts.size());
  for (size_t i = 0; i < desc.vertex_layouts.size(); ++i) {
    const VertexBufferLayout& src = desc.vertex_layouts[i];
    attr_storage[i].reserve(src.attributes.size());
    for (const VertexAttribute& a : src.attributes) {
      WGPUVertexAttribute wa = WGPU_VERTEX_ATTRIBUTE_INIT;
      wa.format = vertex_format_to_wgpu(a.format);
      wa.offset = a.offset;
      wa.shaderLocation = a.location;
      attr_storage[i].push_back(wa);
    }
    v_layouts[i] = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    v_layouts[i].arrayStride = src.stride;
    v_layouts[i].stepMode =
      src.step_mode == VertexStepMode::Instance ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
    v_layouts[i].attributeCount = attr_storage[i].size();
    v_layouts[i].attributes = attr_storage[i].empty() ? nullptr : attr_storage[i].data();
  }

  WGPUVertexState vertex_state = WGPU_VERTEX_STATE_INIT;
  vertex_state.module = vs->module;
  vertex_state.entryPoint = to_wgpu_string(desc.vertex_entry);
  vertex_state.bufferCount = v_layouts.size();
  vertex_state.buffers = v_layouts.empty() ? nullptr : v_layouts.data();

  WGPUPrimitiveState primitive = WGPU_PRIMITIVE_STATE_INIT;
  primitive.topology = topology_to_wgpu(desc.raster.topology);
  primitive.frontFace = front_face_to_wgpu(desc.raster.front_face);
  primitive.cullMode = cull_mode_to_wgpu(desc.raster.cull);

  WGPUMultisampleState multisample = WGPU_MULTISAMPLE_STATE_INIT;
  multisample.count = desc.sample_count;
  multisample.mask = 0xFFFFFFFFu;

  std::vector<WGPUColorTargetState> color_targets;
  std::vector<WGPUBlendState> blend_states(desc.color_targets.size());
  color_targets.reserve(desc.color_targets.size());
  for (size_t i = 0; i < desc.color_targets.size(); ++i) {
    const ColorTargetDesc& ct = desc.color_targets[i];
    const WGPUTextureFormat fmt = rhi_format_to_wgpu(ct.format);
    if (fmt == WGPUTextureFormat_Undefined) {
      wgpuPipelineLayoutRelease(pipeline_layout);
      return {};
    }
    WGPUColorTargetState wct = WGPU_COLOR_TARGET_STATE_INIT;
    wct.format = fmt;
    wct.writeMask = ct.blend.write_mask;
    if (ct.blend.enabled) {
      blend_states[i] = WGPU_BLEND_STATE_INIT;
      blend_states[i].color.operation = blend_op_to_wgpu(ct.blend.color_op);
      blend_states[i].color.srcFactor = blend_factor_to_wgpu(ct.blend.src_color);
      blend_states[i].color.dstFactor = blend_factor_to_wgpu(ct.blend.dst_color);
      blend_states[i].alpha.operation = blend_op_to_wgpu(ct.blend.alpha_op);
      blend_states[i].alpha.srcFactor = blend_factor_to_wgpu(ct.blend.src_alpha);
      blend_states[i].alpha.dstFactor = blend_factor_to_wgpu(ct.blend.dst_alpha);
      wct.blend = &blend_states[i];
    }
    color_targets.push_back(wct);
  }

  WGPUFragmentState fragment_state = WGPU_FRAGMENT_STATE_INIT;
  if (fs != nullptr) {
    fragment_state.module = fs->module;
    fragment_state.entryPoint = to_wgpu_string(desc.fragment_entry);
    fragment_state.targetCount = color_targets.size();
    fragment_state.targets = color_targets.empty() ? nullptr : color_targets.data();
  }

  WGPUDepthStencilState depth_state = WGPU_DEPTH_STENCIL_STATE_INIT;
  const bool has_depth = desc.depth_stencil.format != Format::Undefined;
  if (has_depth) {
    depth_state.format = rhi_format_to_wgpu(desc.depth_stencil.format);
    depth_state.depthWriteEnabled = desc.depth_stencil.depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    depth_state.depthCompare =
      desc.depth_stencil.depth_test ? compare_op_to_wgpu(desc.depth_stencil.depth_compare) : WGPUCompareFunction_Always;
    depth_state.depthBias = static_cast<int32_t>(desc.depth_stencil.depth_bias);
    depth_state.depthBiasSlopeScale = desc.depth_stencil.depth_bias_slope;
  }

  WGPURenderPipelineDescriptor rp_desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  rp_desc.label = to_wgpu_string(desc.debug_name);
  rp_desc.layout = pipeline_layout;
  rp_desc.vertex = vertex_state;
  rp_desc.primitive = primitive;
  rp_desc.multisample = multisample;
  rp_desc.depthStencil = has_depth ? &depth_state : nullptr;
  rp_desc.fragment = fs != nullptr ? &fragment_state : nullptr;

  WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(impl_->device, &rp_desc);
  wgpuPipelineLayoutRelease(pipeline_layout);
  if (!pipeline) {
    return {};
  }
  const GraphicsPipeline handle = impl_->graphics_pipelines.allocate(
    Impl::GraphicsPipelineData{pipeline, desc.push_uniform_size, static_cast<uint32_t>(desc.bind_group_layouts.size())});
  if (!handle) {
    wgpuRenderPipelineRelease(pipeline);
  }
  return handle;
}

ComputePipeline WebGPUDevice::create_compute_pipeline(const ComputePipelineDesc& desc) {
  if (!impl_->device || desc.push_uniform_size > MAX_PUSH_UNIFORM_SIZE) {
    return {};
  }
  const size_t max_user_groups = desc.push_uniform_size > 0 ? (MAX_BIND_GROUPS - 1) : MAX_BIND_GROUPS;
  if (desc.bind_group_layouts.size() > max_user_groups) {
    return {};
  }
  Impl::ShaderData* cs = impl_->shaders.get(desc.compute_shader);
  if (!cs || !desc.entry || desc.entry[0] == '\0') {
    return {};
  }

  std::vector<WGPUBindGroupLayout> bgls;
  for (BindGroupLayout bgl_handle : desc.bind_group_layouts) {
    Impl::BindGroupLayoutData* bgl = impl_->bind_group_layouts.get(bgl_handle);
    if (!bgl) {
      return {};
    }
    bgls.push_back(bgl->layout);
  }
  if (desc.push_uniform_size > 0) {
    if (!impl_->ensure_push_uniform_resources() || !impl_->ensure_empty_bind_group_layout()) {
      return {};
    }
    while (bgls.size() < MAX_BIND_GROUPS - 1) {
      bgls.push_back(impl_->empty_bgl);
    }
    bgls.push_back(impl_->push_bgl);
  }

  WGPUPipelineLayoutDescriptor pl_desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pl_desc.label = to_wgpu_string(desc.debug_name);
  pl_desc.bindGroupLayoutCount = bgls.size();
  pl_desc.bindGroupLayouts = bgls.empty() ? nullptr : bgls.data();
  WGPUPipelineLayout pipeline_layout = wgpuDeviceCreatePipelineLayout(impl_->device, &pl_desc);
  if (!pipeline_layout) {
    return {};
  }

  WGPUComputePipelineDescriptor cp_desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
  cp_desc.label = to_wgpu_string(desc.debug_name);
  cp_desc.layout = pipeline_layout;
  cp_desc.compute.module = cs->module;
  cp_desc.compute.entryPoint = to_wgpu_string(desc.entry);
  WGPUComputePipeline pipeline = wgpuDeviceCreateComputePipeline(impl_->device, &cp_desc);
  wgpuPipelineLayoutRelease(pipeline_layout);
  if (!pipeline) {
    return {};
  }
  const ComputePipeline handle = impl_->compute_pipelines.allocate(
    Impl::ComputePipelineData{pipeline, desc.push_uniform_size, static_cast<uint32_t>(desc.bind_group_layouts.size())});
  if (!handle) {
    wgpuComputePipelineRelease(pipeline);
  }
  return handle;
}

void WebGPUDevice::destroy(Buffer buffer) {
  Impl::BufferData data{};
  if (impl_->buffers.remove(buffer, data) && data.buffer) {
    wgpuBufferRelease(data.buffer);
  }
}

void WebGPUDevice::destroy(Texture texture) {
  Impl::TextureData data{};
  if (impl_->textures.remove(texture, data)) {
    if (data.view) {
      wgpuTextureViewRelease(data.view);
    }
    if (data.texture) {
      wgpuTextureRelease(data.texture);
    }
  }
}

void WebGPUDevice::destroy(Sampler sampler) {
  Impl::SamplerData data{};
  if (impl_->samplers.remove(sampler, data) && data.sampler) {
    wgpuSamplerRelease(data.sampler);
  }
}

void WebGPUDevice::destroy(Shader shader) {
  Impl::ShaderData data{};
  if (impl_->shaders.remove(shader, data) && data.module) {
    wgpuShaderModuleRelease(data.module);
  }
}

void WebGPUDevice::destroy(BindGroupLayout layout) {
  Impl::BindGroupLayoutData data{};
  if (impl_->bind_group_layouts.remove(layout, data) && data.layout) {
    wgpuBindGroupLayoutRelease(data.layout);
  }
}

void WebGPUDevice::destroy(BindGroup group) {
  Impl::BindGroupData data{};
  if (impl_->bind_groups.remove(group, data) && data.group) {
    wgpuBindGroupRelease(data.group);
  }
}

void WebGPUDevice::destroy(GraphicsPipeline pipeline) {
  Impl::GraphicsPipelineData data{};
  if (impl_->graphics_pipelines.remove(pipeline, data) && data.pipeline) {
    wgpuRenderPipelineRelease(data.pipeline);
  }
}

void WebGPUDevice::destroy(ComputePipeline pipeline) {
  Impl::ComputePipelineData data{};
  if (impl_->compute_pipelines.remove(pipeline, data) && data.pipeline) {
    wgpuComputePipelineRelease(data.pipeline);
  }
}

void WebGPUDevice::destroy(Readback readback) {
  Impl::ReadbackData data{};
  if (impl_->readbacks.remove(readback, data) && data.state) {
    data.state->destroyed = true;
    if (data.state->buffer) {
      wgpuBufferRelease(data.state->buffer);
      data.state->buffer = nullptr;
    }
  }
}

} // namespace rhi::webgpu
