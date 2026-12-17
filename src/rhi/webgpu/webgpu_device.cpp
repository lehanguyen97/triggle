// Emscripten WebGPU backend (browser only).
//
// Scope: async adapter/device init, buffers + queue uploads, WGSL shader
// module, one render pipeline, one bind group, single color pass. Textures,
// samplers, and push uniforms are future work. Frame pacing follows the
// browser: present() is a no-op because the browser presents on return.

#include "rhi/webgpu/webgpu_device.h"

#include <SDL3/SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <webgpu/webgpu.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint32_t HANDLE_INDEX_MASK = 0xFFFFu;
constexpr uint32_t SWAPCHAIN_SENTINEL = 1u;
constexpr uint64_t UPLOAD_PAD_MASK = 3u;

enum class SlotKind { Empty, Buffer, Shader, Pipeline, Group };

struct Slot {
  uint16_t generation = 0;
  bool active = false;
  SlotKind kind = SlotKind::Empty;
  WGPUBuffer buffer = nullptr;
  size_t buffer_size = 0;
  WGPUShaderModule shader = nullptr;
  std::string vs_entry;
  std::string fs_entry;
  WGPURenderPipeline pipeline = nullptr;
  WGPUBindGroup group = nullptr;
};

uint32_t make_handle(uint16_t generation, uint32_t index) {
  return (static_cast<uint32_t>(generation) << 16u) | index;
}

size_t round_up_4(size_t size) {
  return (size + UPLOAD_PAD_MASK) & ~static_cast<size_t>(UPLOAD_PAD_MASK);
}

WGPUBufferUsage buffer_usage_for(RUse use) {
  switch (use) {
  case RUse::Vertex:
    return WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
  case RUse::Index:
    return WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst;
  case RUse::Uniform:
    return WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
  case RUse::Storage:
    return WGPUBufferUsage_None;
  }
  return WGPUBufferUsage_None;
}

bool vertex_format_for(uint8_t fmt, WGPUVertexFormat& out) {
  switch (fmt) {
  case 0:
    out = WGPUVertexFormat_Float32;
    return true;
  case 1:
    out = WGPUVertexFormat_Float32x2;
    return true;
  case 2:
    out = WGPUVertexFormat_Float32x3;
    return true;
  case 3:
    out = WGPUVertexFormat_Float32x4;
    return true;
  default:
    return false;
  }
}

size_t vertex_format_size(uint8_t fmt) {
  switch (fmt) {
  case 0:
    return 4;
  case 1:
    return 8;
  case 2:
    return 12;
  case 3:
    return 16;
  default:
    return 0;
  }
}

// Canvas contexts reject -srgb formats, so the test target mirrors the Vulkan
// sRGB swapchain with an offscreen sRGB texture.
WGPUTextureFormat srgb_format_for(WGPUTextureFormat format) {
  switch (format) {
  case WGPUTextureFormat_RGBA8Unorm:
    return WGPUTextureFormat_RGBA8UnormSrgb;
  case WGPUTextureFormat_BGRA8Unorm:
    return WGPUTextureFormat_BGRA8UnormSrgb;
  default:
    return format;
  }
}

} // namespace

struct WebGPUDevice::Impl {
  enum class Phase { Idle, AdapterRequested, DeviceRequested, Ready, Failed };

  struct FrameCmd final : public Cmd {
    void begin_render_pass(const RPassDesc& desc) override;
    void bind_pipeline(RPipelineHandle handle) override;
    void bind_group(uint8_t group, RGroupHandle handle) override;
    void bind_vertex(RBufferHandle handle) override;
    void bind_index(RBufferHandle handle) override;
    void push_vertex_uniform(uint8_t, const void*, size_t) override {}
    void push_fragment_uniform(uint8_t, const void*, size_t) override {}
    void draw_indexed(uint32_t base, uint32_t count, uint32_t instances) override;
    void end_pass() override;

    Impl* impl = nullptr;
    WGPUCommandEncoder encoder = nullptr;
    WGPURenderPassEncoder pass = nullptr;
    WGPUTextureView view = nullptr;
    WGPUTexture texture = nullptr;
    RPipelineHandle pipeline{};
    RGroupHandle groups[2]{};
    RBufferHandle vertex{};
    RBufferHandle index{};
    bool broken = false;
    bool pass_open = false;
  };

  WGPUInstance instance = nullptr;
  WGPUSurface surface = nullptr;
  WGPUAdapter adapter = nullptr;
  WGPUDevice device = nullptr;
  WGPUQueue queue = nullptr;
  WGPUTextureFormat surface_format = WGPUTextureFormat_Undefined;
  WGPUBindGroupLayout group_layouts[2] = {nullptr, nullptr};
  uint32_t surface_width = 800;
  uint32_t surface_height = 600;
  bool zero_size = false;
  bool cmd_active = false;
  bool readback_enabled = false;
  bool readback_pending = false;
  bool readback_bgra = false;
  WGPUTextureFormat readback_format = WGPUTextureFormat_Undefined;
  WGPUTexture readback_texture = nullptr;
  WGPUBuffer readback_buffer = nullptr;
  uint64_t readback_size = 0;
  uint32_t readback_bytes_per_row = 0;
  uint32_t readback_width = 0;
  uint32_t readback_height = 0;
  std::vector<uint8_t> readback_tight;
  Phase phase = Phase::Idle;
  std::vector<Slot> slots;
  FrameCmd cmd;

  static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1,
    void* userdata2);
  static void on_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1,
    void* userdata2);
  static void on_device_error(WGPUDevice const* device, WGPUErrorType type, WGPUStringView message, void* userdata1,
    void* userdata2);
  static void on_readback_submitted(WGPUQueueWorkDoneStatus status, WGPUStringView message, void* userdata1,
    void* userdata2);
  static void on_readback(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1, void* userdata2);

  void configure_surface();
  bool ensure_readback_texture();
  uint32_t alloc_slot(SlotKind kind);
  Slot* resolve(uint32_t raw_handle, SlotKind kind);
  bool ensure_group_layout(uint8_t group);
};

void WebGPUDevice::Impl::on_device_error(WGPUDevice const*, WGPUErrorType type, WGPUStringView message, void*, void*) {
  const int length = message.length == WGPU_STRLEN ? -1 : static_cast<int>(message.length);
  SDL_Log("WebGPU device error (%d): %.*s", static_cast<int>(type), length, message.data);
  if (message.data) {
    EM_ASM(
      {
        window.__triggle_test = window.__triggle_test || {};
        var end = $1 < 0 ? HEAPU8.indexOf(0, $0) : $0 + $1;
        window.__triggle_test.device_error = UTF8ToString($0, end - $0);
      },
      message.data, length);
  }
}

void WebGPUDevice::Impl::on_readback_submitted(WGPUQueueWorkDoneStatus status, WGPUStringView, void* userdata1, void*) {
  auto* self = static_cast<Impl*>(userdata1);
  if (!self) {
    return;
  }
  if (status != WGPUQueueWorkDoneStatus_Success) {
    self->readback_pending = false;
    EM_ASM(
      {
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: -2, error: UTF8ToString($0) + " (" + $1 + ")" });
      },
      "queue work done failed", static_cast<int>(status));
    return;
  }
  WGPUBufferMapCallbackInfo callback_info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  callback_info.mode = WGPUCallbackMode_AllowSpontaneous;
  callback_info.callback = Impl::on_readback;
  callback_info.userdata1 = self;
  wgpuBufferMapAsync(self->readback_buffer, WGPUMapMode_Read, 0, self->readback_size, callback_info);
}

void WebGPUDevice::Impl::on_readback(WGPUMapAsyncStatus status, WGPUStringView, void* userdata1, void*) {
  auto* self = static_cast<Impl*>(userdata1);
  if (!self) {
    return;
  }
  self->readback_pending = false;
  if (status != WGPUMapAsyncStatus_Success) {
    EM_ASM(
      {
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: -2, error: UTF8ToString($0) + " (" + $1 + ")" });
      },
      "buffer map failed", static_cast<int>(status));
    return;
  }
  const void* data = wgpuBufferGetConstMappedRange(self->readback_buffer, 0, self->readback_size);
  if (!data) {
    EM_ASM({
      window.__triggle_test = window.__triggle_test || {};
      window.__triggle_test.readback = ({ status: -1, error: "mapped range unavailable" });
    });
    wgpuBufferUnmap(self->readback_buffer);
    return;
  }
  const uint32_t width = self->readback_width;
  const uint32_t height = self->readback_height;
  const uint32_t row_pitch = self->readback_bytes_per_row;
  const auto* source = static_cast<const uint8_t*>(data);
  const size_t row_bytes = static_cast<size_t>(width) * 4;
  // Repack the padded rows and swap BGRA to RGBA when the surface format
  // demands it. WebGPU readback rows are already top-down, so no flip is
  // applied and the driver consumes tight top-down RGBA8 directly.
  self->readback_tight.resize(row_bytes * height);
  uint8_t* destination = self->readback_tight.data();
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* source_row = source + static_cast<size_t>(y) * row_pitch;
    uint8_t* destination_row = destination + static_cast<size_t>(y) * row_bytes;
    if (!self->readback_bgra) {
      std::memcpy(destination_row, source_row, row_bytes);
      continue;
    }
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* source_pixel = source_row + static_cast<size_t>(x) * 4;
      uint8_t* destination_pixel = destination_row + static_cast<size_t>(x) * 4;
      destination_pixel[0] = source_pixel[2];
      destination_pixel[1] = source_pixel[1];
      destination_pixel[2] = source_pixel[0];
      destination_pixel[3] = source_pixel[3];
    }
  }
  // Hand the normalized pixels to the browser harness as base64; the
  // Emscripten heap is the only bridge out of wasm without extra JS glue.
  EM_ASM(
    {
      try {
        var start = Number($0);
        var bytes = HEAPU8.subarray(start, start + Number($1));
        var chunks = [];
        var chunk_size = 0x8000;
        for (var offset = 0; offset < bytes.length; offset += chunk_size) {
          chunks.push(String.fromCharCode.apply(null, bytes.subarray(offset, offset + chunk_size)));
        }
        var encoded = btoa(chunks.join(""));
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: 1, width: $2, height: $3, base64: encoded });
      } catch (error) {
        window.__triggle_test = window.__triggle_test || {};
        window.__triggle_test.readback = ({ status: -3, error: String(error) });
      }
    },
    self->readback_tight.data(), static_cast<uint32_t>(self->readback_tight.size()), width, height);
  wgpuBufferUnmap(self->readback_buffer);
}

void WebGPUDevice::Impl::on_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message,
  void* userdata1, void*) {
  auto* self = static_cast<Impl*>(userdata1);
  if (status != WGPURequestAdapterStatus_Success) {
    const int length = message.length == WGPU_STRLEN ? -1 : static_cast<int>(message.length);
    SDL_Log("WebGPU adapter request failed: %.*s", length, message.data);
    self->phase = Phase::Failed;
    return;
  }
  self->adapter = adapter;

  WGPUDeviceDescriptor device_desc = WGPU_DEVICE_DESCRIPTOR_INIT;
  device_desc.label = {"triggle_device", WGPU_STRLEN};
  device_desc.uncapturedErrorCallbackInfo.callback = Impl::on_device_error;

  WGPURequestDeviceCallbackInfo callback_info = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  callback_info.mode = WGPUCallbackMode_AllowSpontaneous;
  callback_info.callback = Impl::on_device;
  callback_info.userdata1 = self;
  self->phase = Phase::DeviceRequested;
  wgpuAdapterRequestDevice(adapter, &device_desc, callback_info);
}

void WebGPUDevice::Impl::on_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message,
  void* userdata1, void*) {
  auto* self = static_cast<Impl*>(userdata1);
  if (status != WGPURequestDeviceStatus_Success) {
    const int length = message.length == WGPU_STRLEN ? -1 : static_cast<int>(message.length);
    SDL_Log("WebGPU device request failed: %.*s", length, message.data);
    self->phase = Phase::Failed;
    return;
  }
  self->device = device;
  self->queue = wgpuDeviceGetQueue(device);

  WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
  wgpuSurfaceGetCapabilities(self->surface, self->adapter, &caps);
  if (caps.formatCount == 0) {
    SDL_Log("WebGPU surface reports no formats");
    wgpuSurfaceCapabilitiesFreeMembers(caps);
    self->phase = Phase::Failed;
    return;
  }
  self->surface_format = caps.formats[0];
  wgpuSurfaceCapabilitiesFreeMembers(caps);

  if (self->adapter) {
    wgpuAdapterRelease(self->adapter);
    self->adapter = nullptr;
  }
  self->configure_surface();
  self->phase = Phase::Ready;
}

void WebGPUDevice::Impl::configure_surface() {
  if (!device || !surface || surface_format == WGPUTextureFormat_Undefined) {
    return;
  }
  EM_ASM({
    window.__triggle_test = window.__triggle_test || {};
    var test = window.__triggle_test;
    test.version = 1;
    if (test.frames === undefined) test.frames = 0;
    if (test.ready === undefined) test.ready = false;
    if (test.error === undefined) test.error = null;
    if (test.device_error === undefined) test.device_error = null;
    if (test.readback === undefined) test.readback = null;
    if (test.resize_requested === undefined) test.resize_requested = null;
    if (test.resize_applied === undefined) test.resize_applied = null;
  });
  readback_enabled = EM_ASM_INT({ return window.__triggle_test && window.__triggle_test.readback_enabled ? 1 : 0; }) != 0;
  readback_format = srgb_format_for(surface_format);
  readback_bgra = readback_format == WGPUTextureFormat_BGRA8Unorm || readback_format == WGPUTextureFormat_BGRA8UnormSrgb;
  WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
  config.device = device;
  config.format = surface_format;
  config.usage = WGPUTextureUsage_RenderAttachment;
  config.width = surface_width;
  config.height = surface_height;
  config.presentMode = WGPUPresentMode_Fifo;
  config.alphaMode = WGPUCompositeAlphaMode_Auto;
  wgpuSurfaceConfigure(surface, &config);

  if (readback_texture) {
    wgpuTextureRelease(readback_texture);
    readback_texture = nullptr;
  }
  if (readback_enabled && !ensure_readback_texture()) {
    readback_enabled = false;
    readback_format = surface_format;
  }
}

bool WebGPUDevice::Impl::ensure_readback_texture() {
  if (!readback_enabled || !device || surface_format == WGPUTextureFormat_Undefined) {
    return false;
  }
  if (readback_texture) {
    return true;
  }
  WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
  desc.label = {"triggle_readback_texture", WGPU_STRLEN};
  desc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
  desc.dimension = WGPUTextureDimension_2D;
  desc.size.width = surface_width;
  desc.size.height = surface_height;
  desc.size.depthOrArrayLayers = 1;
  desc.format = readback_format;
  desc.mipLevelCount = 1;
  desc.sampleCount = 1;
  readback_texture = wgpuDeviceCreateTexture(device, &desc);
  return readback_texture != nullptr;
}

uint32_t WebGPUDevice::Impl::alloc_slot(SlotKind kind) {
  for (size_t index = 0; index < slots.size(); ++index) {
    Slot& slot = slots[index];
    if (slot.active) {
      continue;
    }
    uint32_t generation = static_cast<uint32_t>(slot.generation) + 1u;
    if (generation > HANDLE_INDEX_MASK || generation == 0) {
      generation = 1u;
    }
    slot = Slot{};
    slot.generation = static_cast<uint16_t>(generation);
    slot.active = true;
    slot.kind = kind;
    return make_handle(slot.generation, static_cast<uint32_t>(index + 1));
  }
  if (slots.size() >= 1024) {
    return 0;
  }
  Slot slot;
  slot.generation = 1;
  slot.active = true;
  slot.kind = kind;
  slots.push_back(slot);
  return make_handle(1, static_cast<uint32_t>(slots.size()));
}

Slot* WebGPUDevice::Impl::resolve(uint32_t raw_handle, SlotKind kind) {
  const uint32_t index = raw_handle & HANDLE_INDEX_MASK;
  const uint16_t generation = static_cast<uint16_t>(raw_handle >> 16u);
  if (index == 0 || index > slots.size()) {
    return nullptr;
  }
  Slot& slot = slots[index - 1];
  if (!slot.active || slot.kind != kind || slot.generation != generation) {
    return nullptr;
  }
  return &slot;
}

bool WebGPUDevice::Impl::ensure_group_layout(uint8_t group) {
  if (group >= 2) {
    return false;
  }
  if (group_layouts[group]) {
    return true;
  }
  if (!device) {
    return false;
  }
  WGPUBufferBindingLayout buffer_binding{};
  buffer_binding.type = WGPUBufferBindingType_Uniform;
  buffer_binding.hasDynamicOffset = false;
  buffer_binding.minBindingSize = 0;
  WGPUBindGroupLayoutEntry entry{};
  entry.binding = 0;
  entry.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
  entry.buffer = buffer_binding;
  WGPUBindGroupLayoutDescriptor layout_desc{};
  layout_desc.label = {"triggle_group_layout", WGPU_STRLEN};
  layout_desc.entryCount = 1;
  layout_desc.entries = &entry;
  group_layouts[group] = wgpuDeviceCreateBindGroupLayout(device, &layout_desc);
  return group_layouts[group] != nullptr;
}

void WebGPUDevice::Impl::FrameCmd::begin_render_pass(const RPassDesc& desc) {
  if (!impl || impl->phase != WebGPUDevice::Impl::Phase::Ready || !desc.color || desc.depth) {
    broken = true;
    return;
  }
  WGPUTexture attachment = nullptr;
  if (impl->readback_enabled && impl->readback_texture) {
    // Test mode renders to an offscreen target of the same format so the
    // pixels can be copied back; the canvas itself is left unpresented.
    attachment = impl->readback_texture;
  } else {
    WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(impl->surface, &surface_texture);
    if (surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
      surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
      broken = true;
      return;
    }
    attachment = surface_texture.texture;
    // Keep the surface texture alive until submit (released in submit()).
    texture = attachment;
  }
  WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  view_desc.label = {"triggle_swapchain_view", WGPU_STRLEN};
  view_desc.format = wgpuTextureGetFormat(attachment);
  view_desc.dimension = WGPUTextureViewDimension_2D;
  view_desc.mipLevelCount = 1;
  view_desc.arrayLayerCount = 1;
  view_desc.aspect = WGPUTextureAspect_All;
  view = wgpuTextureCreateView(attachment, &view_desc);
  if (!view) {
    if (texture) {
      wgpuTextureRelease(texture);
      texture = nullptr;
    }
    broken = true;
    return;
  }

  WGPUCommandEncoderDescriptor encoder_desc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
  encoder_desc.label = {"triggle_encoder", WGPU_STRLEN};
  encoder = wgpuDeviceCreateCommandEncoder(impl->device, &encoder_desc);
  if (!encoder) {
    wgpuTextureViewRelease(view);
    view = nullptr;
    wgpuTextureRelease(texture);
    texture = nullptr;
    broken = true;
    return;
  }

  WGPURenderPassColorAttachment color_attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  color_attachment.view = view;
  color_attachment.loadOp = desc.load_c == RLoad::Clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
  color_attachment.storeOp = desc.store_c == RStore::Store ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
  color_attachment.clearValue = {
    static_cast<double>(desc.clear_c[0]),
    static_cast<double>(desc.clear_c[1]),
    static_cast<double>(desc.clear_c[2]),
    static_cast<double>(desc.clear_c[3]),
  };
  WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  pass_desc.colorAttachmentCount = 1;
  pass_desc.colorAttachments = &color_attachment;
  pass = wgpuCommandEncoderBeginRenderPass(encoder, &pass_desc);
  pass_open = pass != nullptr;
  broken = !pass_open;
}

void WebGPUDevice::Impl::FrameCmd::bind_pipeline(RPipelineHandle handle) {
  pipeline = handle;
  groups[0] = {};
  groups[1] = {};
}

void WebGPUDevice::Impl::FrameCmd::bind_group(uint8_t group, RGroupHandle handle) {
  if (group < 2) {
    groups[group] = handle;
  }
}

void WebGPUDevice::Impl::FrameCmd::bind_vertex(RBufferHandle handle) {
  vertex = handle;
}

void WebGPUDevice::Impl::FrameCmd::bind_index(RBufferHandle handle) {
  index = handle;
}

void WebGPUDevice::Impl::FrameCmd::draw_indexed(uint32_t base, uint32_t count, uint32_t instances) {
  if (broken || !pass_open || !impl) {
    return;
  }
  Slot* pipeline_slot = impl->resolve(pipeline.raw, SlotKind::Pipeline);
  Slot* vertex_slot = impl->resolve(vertex.raw, SlotKind::Buffer);
  Slot* index_slot = impl->resolve(index.raw, SlotKind::Buffer);
  if (!pipeline_slot || !vertex_slot || !index_slot) {
    return;
  }
  wgpuRenderPassEncoderSetPipeline(pass, pipeline_slot->pipeline);
  for (uint8_t group = 0; group < 2; ++group) {
    if (!groups[group]) {
      continue;
    }
    Slot* group_slot = impl->resolve(groups[group].raw, SlotKind::Group);
    if (!group_slot) {
      return;
    }
    wgpuRenderPassEncoderSetBindGroup(pass, group, group_slot->group, 0, nullptr);
  }
  wgpuRenderPassEncoderSetVertexBuffer(pass, 0, vertex_slot->buffer, 0, vertex_slot->buffer_size);
  wgpuRenderPassEncoderSetIndexBuffer(pass, index_slot->buffer, WGPUIndexFormat_Uint16, 0, index_slot->buffer_size);
  wgpuRenderPassEncoderDrawIndexed(pass, count, instances, base, 0, 0);
}

void WebGPUDevice::Impl::FrameCmd::end_pass() {
  if (pass_open && pass) {
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
  }
  pass = nullptr;
  pass_open = false;
}

WebGPUDevice::WebGPUDevice() : impl_(new Impl()) {
  impl_->cmd.impl = impl_.get();
}

WebGPUDevice::~WebGPUDevice() {
  shutdown();
}

void WebGPUDevice::shutdown() {
  if (!impl_) {
    return;
  }
  for (Slot& slot : impl_->slots) {
    if (!slot.active) {
      continue;
    }
    switch (slot.kind) {
    case SlotKind::Buffer:
      if (slot.buffer) {
        wgpuBufferRelease(slot.buffer);
      }
      break;
    case SlotKind::Shader:
      if (slot.shader) {
        wgpuShaderModuleRelease(slot.shader);
      }
      break;
    case SlotKind::Pipeline:
      if (slot.pipeline) {
        wgpuRenderPipelineRelease(slot.pipeline);
      }
      break;
    case SlotKind::Group:
      if (slot.group) {
        wgpuBindGroupRelease(slot.group);
      }
      break;
    case SlotKind::Empty:
      break;
    }
    slot = Slot{};
  }
  for (uint8_t group = 0; group < 2; ++group) {
    if (impl_->group_layouts[group]) {
      wgpuBindGroupLayoutRelease(impl_->group_layouts[group]);
      impl_->group_layouts[group] = nullptr;
    }
  }
  if (impl_->cmd.pass) {
    wgpuRenderPassEncoderRelease(impl_->cmd.pass);
    impl_->cmd.pass = nullptr;
  }
  if (impl_->cmd.encoder) {
    wgpuCommandEncoderRelease(impl_->cmd.encoder);
    impl_->cmd.encoder = nullptr;
  }
  if (impl_->cmd.view) {
    wgpuTextureViewRelease(impl_->cmd.view);
    impl_->cmd.view = nullptr;
  }
  if (impl_->cmd.texture) {
    wgpuTextureRelease(impl_->cmd.texture);
    impl_->cmd.texture = nullptr;
  }
  if (impl_->readback_buffer) {
    wgpuBufferRelease(impl_->readback_buffer);
    impl_->readback_buffer = nullptr;
  }
  if (impl_->readback_texture) {
    wgpuTextureRelease(impl_->readback_texture);
    impl_->readback_texture = nullptr;
  }
  if (impl_->surface) {
    wgpuSurfaceUnconfigure(impl_->surface);
  }
  if (impl_->queue) {
    wgpuQueueRelease(impl_->queue);
    impl_->queue = nullptr;
  }
  if (impl_->device) {
    wgpuDeviceRelease(impl_->device);
    impl_->device = nullptr;
  }
  if (impl_->adapter) {
    wgpuAdapterRelease(impl_->adapter);
    impl_->adapter = nullptr;
  }
  if (impl_->surface) {
    wgpuSurfaceRelease(impl_->surface);
    impl_->surface = nullptr;
  }
  if (impl_->instance) {
    wgpuInstanceRelease(impl_->instance);
    impl_->instance = nullptr;
  }
  impl_->surface_format = WGPUTextureFormat_Undefined;
  impl_->cmd_active = false;
  impl_->cmd.pass_open = false;
  impl_->cmd.broken = false;
  impl_->phase = Impl::Phase::Idle;
}

RDeviceState WebGPUDevice::state() const {
  switch (impl_->phase) {
  case Impl::Phase::Idle:
    return RDeviceState::Idle;
  case Impl::Phase::AdapterRequested:
  case Impl::Phase::DeviceRequested:
    return RDeviceState::Pending;
  case Impl::Phase::Ready:
    return RDeviceState::Ready;
  case Impl::Phase::Failed:
    return RDeviceState::Failed;
  }
  return RDeviceState::Failed;
}

void WebGPUDevice::tick() {
  if (impl_->instance != nullptr) {
    wgpuInstanceProcessEvents(impl_->instance);
  }
}

RErr WebGPUDevice::init(void* sdl_window) {
  if (impl_->phase != Impl::Phase::Idle) {
    return RErr::BadState;
  }
  auto* window = static_cast<SDL_Window*>(sdl_window);
  if (window) {
    int width = 0;
    int height = 0;
    if (SDL_GetWindowSizeInPixels(window, &width, &height) && width > 0 && height > 0) {
      impl_->surface_width = static_cast<uint32_t>(width);
      impl_->surface_height = static_cast<uint32_t>(height);
    }
  }

  impl_->instance = wgpuCreateInstance(nullptr);
  if (!impl_->instance) {
    impl_->phase = Impl::Phase::Failed;
    return RErr::OOM;
  }
  WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas_source =
    WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
  canvas_source.selector = {"#canvas", WGPU_STRLEN};
  WGPUSurfaceDescriptor surface_desc = WGPU_SURFACE_DESCRIPTOR_INIT;
  surface_desc.nextInChain = &canvas_source.chain;
  impl_->surface = wgpuInstanceCreateSurface(impl_->instance, &surface_desc);
  if (!impl_->surface) {
    impl_->phase = Impl::Phase::Failed;
    return RErr::OOM;
  }

  WGPURequestAdapterOptions adapter_opts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
  adapter_opts.compatibleSurface = impl_->surface;
  WGPURequestAdapterCallbackInfo callback_info = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
  callback_info.mode = WGPUCallbackMode_AllowSpontaneous;
  callback_info.callback = Impl::on_adapter;
  callback_info.userdata1 = impl_.get();
  impl_->phase = Impl::Phase::AdapterRequested;
  wgpuInstanceRequestAdapter(impl_->instance, &adapter_opts, callback_info);
  return RErr::Ok;
}

RErr WebGPUDevice::resize(uint32_t w, uint32_t h) {
  if (w == 0 || h == 0) {
    impl_->zero_size = true;
    return RErr::Ok;
  }
  if (impl_->readback_buffer && (w != impl_->surface_width || h != impl_->surface_height)) {
    wgpuBufferRelease(impl_->readback_buffer);
    impl_->readback_buffer = nullptr;
  }
  impl_->surface_width = w;
  impl_->surface_height = h;
  impl_->zero_size = false;
  if (impl_->phase == Impl::Phase::Ready) {
    impl_->configure_surface();
  }
  return RErr::Ok;
}

RBufferHandle WebGPUDevice::create_buffer(const RBufferDesc& desc) {
  if (!impl_->device || desc.size == 0) {
    return {};
  }
  const WGPUBufferUsage usage = buffer_usage_for(desc.use);
  if (usage == WGPUBufferUsage_None) {
    return {};
  }
  WGPUBufferDescriptor buffer_desc{};
  buffer_desc.label = {"triggle_buffer", WGPU_STRLEN};
  buffer_desc.usage = usage;
  buffer_desc.size = round_up_4(desc.size);
  buffer_desc.mappedAtCreation = false;
  WGPUBuffer buffer = wgpuDeviceCreateBuffer(impl_->device, &buffer_desc);
  if (!buffer) {
    return {};
  }
  const RBufferHandle handle{impl_->alloc_slot(SlotKind::Buffer)};
  Slot* slot = impl_->resolve(handle.raw, SlotKind::Buffer);
  if (!slot) {
    wgpuBufferRelease(buffer);
    return {};
  }
  slot->buffer = buffer;
  slot->buffer_size = buffer_desc.size;
  return handle;
}

RTextureHandle WebGPUDevice::create_texture(const RTextureDesc&) {
  return {};
}

RSamplerHandle WebGPUDevice::create_sampler(const RSamplerDesc&) {
  return {};
}

RShaderHandle WebGPUDevice::create_shader(const RShaderBlob& blob, const RShaderLayout& layout) {
  if (!impl_->device || !blob.wgsl || blob.wgsl_size == 0 || !blob.vs_entry || !blob.fs_entry) {
    return {};
  }
  const std::string source(reinterpret_cast<const char*>(blob.wgsl), blob.wgsl_size);
  WGPUShaderSourceWGSL wgsl_source = WGPU_SHADER_SOURCE_WGSL_INIT;
  wgsl_source.code = {source.data(), WGPU_STRLEN};
  WGPUShaderModuleDescriptor module_desc{};
  module_desc.label = {"triggle_shader", WGPU_STRLEN};
  module_desc.nextInChain = &wgsl_source.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(impl_->device, &module_desc);
  if (!module) {
    return {};
  }
  const RShaderHandle handle{impl_->alloc_slot(SlotKind::Shader)};
  Slot* slot = impl_->resolve(handle.raw, SlotKind::Shader);
  if (!slot) {
    wgpuShaderModuleRelease(module);
    return {};
  }
  slot->shader = module;
  slot->vs_entry = blob.vs_entry;
  slot->fs_entry = blob.fs_entry;
  (void)layout;
  return handle;
}

RPipelineHandle WebGPUDevice::create_pipeline(const RPipelineDesc& desc) {
  if (!impl_->device || impl_->surface_format == WGPUTextureFormat_Undefined) {
    return {};
  }
  Slot* shader_slot = impl_->resolve(desc.shader.raw, SlotKind::Shader);
  if (!shader_slot || desc.attr_count == 0 || desc.attr_count > 8 || desc.stride == 0) {
    return {};
  }
  WGPUVertexAttribute attributes[8];
  size_t offset = 0;
  for (uint8_t i = 0; i < desc.attr_count; ++i) {
    WGPUVertexFormat format = WGPUVertexFormat_Float32;
    if (!vertex_format_for(desc.attrs[i].fmt, format)) {
      return {};
    }
    attributes[i].format = format;
    attributes[i].offset = offset;
    attributes[i].shaderLocation = desc.attrs[i].slot;
    offset += vertex_format_size(desc.attrs[i].fmt);
  }
  if (offset != desc.stride) {
    return {};
  }
  if (!impl_->ensure_group_layout(0)) {
    return {};
  }

  WGPUVertexBufferLayout buffer_layout{};
  buffer_layout.arrayStride = desc.stride;
  buffer_layout.stepMode = WGPUVertexStepMode_Vertex;
  buffer_layout.attributeCount = desc.attr_count;
  buffer_layout.attributes = attributes;
  WGPUVertexState vertex_state{};
  vertex_state.module = shader_slot->shader;
  vertex_state.entryPoint = {shader_slot->vs_entry.c_str(), WGPU_STRLEN};
  vertex_state.bufferCount = 1;
  vertex_state.buffers = &buffer_layout;
  WGPUPrimitiveState primitive{};
  primitive.topology = WGPUPrimitiveTopology_TriangleList;
  primitive.frontFace = WGPUFrontFace_CCW;
  primitive.cullMode = desc.cull == 0 ? WGPUCullMode_None : desc.cull == 1 ? WGPUCullMode_Front : WGPUCullMode_Back;
  WGPUMultisampleState multisample{};
  multisample.count = 1;
  multisample.mask = 0xFFFFFFFFu;
  WGPUColorTargetState color_target{};
  color_target.format = impl_->readback_enabled && impl_->readback_format != WGPUTextureFormat_Undefined
    ? impl_->readback_format
    : impl_->surface_format;
  color_target.writeMask = WGPUColorWriteMask_All;
  WGPUFragmentState fragment_state{};
  fragment_state.module = shader_slot->shader;
  fragment_state.entryPoint = {shader_slot->fs_entry.c_str(), WGPU_STRLEN};
  fragment_state.targetCount = 1;
  fragment_state.targets = &color_target;
  WGPUPipelineLayoutDescriptor pipeline_layout_desc{};
  pipeline_layout_desc.label = {"triggle_pipeline_layout", WGPU_STRLEN};
  pipeline_layout_desc.bindGroupLayoutCount = 1;
  pipeline_layout_desc.bindGroupLayouts = &impl_->group_layouts[0];
  WGPUPipelineLayout pipeline_layout = wgpuDeviceCreatePipelineLayout(impl_->device, &pipeline_layout_desc);
  if (!pipeline_layout) {
    return {};
  }
  WGPURenderPipelineDescriptor pipeline_desc{};
  pipeline_desc.label = {"triggle_pipeline", WGPU_STRLEN};
  pipeline_desc.layout = pipeline_layout;
  pipeline_desc.vertex = vertex_state;
  pipeline_desc.primitive = primitive;
  pipeline_desc.multisample = multisample;
  pipeline_desc.fragment = &fragment_state;
  WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(impl_->device, &pipeline_desc);
  wgpuPipelineLayoutRelease(pipeline_layout);
  if (!pipeline) {
    return {};
  }
  const RPipelineHandle handle{impl_->alloc_slot(SlotKind::Pipeline)};
  Slot* slot = impl_->resolve(handle.raw, SlotKind::Pipeline);
  if (!slot) {
    wgpuRenderPipelineRelease(pipeline);
    return {};
  }
  slot->pipeline = pipeline;
  return handle;
}

RGroupHandle WebGPUDevice::create_group(uint8_t group, const RGroupResource* res, size_t n) {
  if (!impl_->device || group >= 2 || !res || n != 1) {
    return {};
  }
  Slot* buffer_slot = impl_->resolve(res[0].raw, SlotKind::Buffer);
  if (!buffer_slot || !impl_->ensure_group_layout(group)) {
    return {};
  }
  WGPUBindGroupEntry entry{};
  entry.binding = 0;
  entry.buffer = buffer_slot->buffer;
  entry.offset = 0;
  entry.size = WGPU_WHOLE_SIZE;
  WGPUBindGroupDescriptor group_desc{};
  group_desc.label = {"triggle_bind_group", WGPU_STRLEN};
  group_desc.layout = impl_->group_layouts[group];
  group_desc.entryCount = 1;
  group_desc.entries = &entry;
  WGPUBindGroup bind_group = wgpuDeviceCreateBindGroup(impl_->device, &group_desc);
  if (!bind_group) {
    return {};
  }
  const RGroupHandle handle{impl_->alloc_slot(SlotKind::Group)};
  Slot* slot = impl_->resolve(handle.raw, SlotKind::Group);
  if (!slot) {
    wgpuBindGroupRelease(bind_group);
    return {};
  }
  slot->group = bind_group;
  return handle;
}

RErr WebGPUDevice::upload_buffer(RBufferHandle dst, size_t off, const void* data, size_t size) {
  Slot* slot = impl_->resolve(dst.raw, SlotKind::Buffer);
  if (!slot || !data) {
    return RErr::BadHandle;
  }
  if (size == 0) {
    return RErr::Ok;
  }
  if (off + size > slot->buffer_size) {
    return RErr::BadState;
  }
  // queueWriteBuffer granularity is 4 bytes; pad short tails with zeros.
  const size_t padded = round_up_4(size);
  if (padded == size) {
    wgpuQueueWriteBuffer(impl_->queue, slot->buffer, off, data, size);
    return RErr::Ok;
  }
  std::vector<uint8_t> staging(padded, 0);
  std::memcpy(staging.data(), data, size);
  wgpuQueueWriteBuffer(impl_->queue, slot->buffer, off, staging.data(), padded);
  return RErr::Ok;
}

RErr WebGPUDevice::upload_texture(RTextureHandle, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, const void*) {
  return RErr::BadState;
}

RErr WebGPUDevice::destroy(RResourceHandle handle) {
  const uint32_t index = handle.raw & HANDLE_INDEX_MASK;
  const uint16_t generation = static_cast<uint16_t>(handle.raw >> 16u);
  if (index == 0 || index > impl_->slots.size()) {
    return RErr::BadHandle;
  }
  Slot& slot = impl_->slots[index - 1];
  if (!slot.active || slot.generation != generation) {
    return RErr::BadHandle;
  }
  // WebGPU objects are reference-counted, so immediate release is safe even
  // mid-frame; in-flight commands keep their own references.
  switch (slot.kind) {
  case SlotKind::Buffer:
    if (slot.buffer) {
      wgpuBufferRelease(slot.buffer);
    }
    break;
  case SlotKind::Shader:
    if (slot.shader) {
      wgpuShaderModuleRelease(slot.shader);
    }
    break;
  case SlotKind::Pipeline:
    if (slot.pipeline) {
      wgpuRenderPipelineRelease(slot.pipeline);
    }
    break;
  case SlotKind::Group:
    if (slot.group) {
      wgpuBindGroupRelease(slot.group);
    }
    break;
  case SlotKind::Empty:
    return RErr::BadHandle;
  }
  uint32_t next_generation = static_cast<uint32_t>(slot.generation) + 1u;
  if (next_generation > HANDLE_INDEX_MASK || next_generation == 0) {
    next_generation = 1u;
  }
  slot = Slot{};
  slot.generation = static_cast<uint16_t>(next_generation);
  return RErr::Ok;
}

Cmd* WebGPUDevice::acquire_cmd() {
  if (impl_->phase != Impl::Phase::Ready || impl_->cmd_active) {
    return nullptr;
  }
  if (impl_->cmd.texture) {
    wgpuTextureRelease(impl_->cmd.texture);
    impl_->cmd.texture = nullptr;
  }
  impl_->cmd_active = true;
  impl_->cmd.pipeline = {};
  impl_->cmd.groups[0] = {};
  impl_->cmd.groups[1] = {};
  impl_->cmd.vertex = {};
  impl_->cmd.index = {};
  impl_->cmd.broken = false;
  impl_->cmd.pass_open = false;
  return &impl_->cmd;
}

bool WebGPUDevice::acquire_swapchain(RTextureHandle* out) {
  if (!out) {
    return false;
  }
  *out = {};
  if (impl_->phase != Impl::Phase::Ready || !impl_->cmd_active || impl_->zero_size) {
    return false;
  }
  *out = RTextureHandle{SWAPCHAIN_SENTINEL};
  return true;
}

RErr WebGPUDevice::submit(Cmd* cmd) {
  if (cmd != &impl_->cmd || !impl_->cmd_active) {
    return RErr::BadState;
  }
  impl_->cmd_active = false;
  if (impl_->cmd.broken) {
    if (impl_->cmd.encoder) {
      wgpuCommandEncoderRelease(impl_->cmd.encoder);
      impl_->cmd.encoder = nullptr;
    }
    if (impl_->cmd.view) {
      wgpuTextureViewRelease(impl_->cmd.view);
      impl_->cmd.view = nullptr;
    }
    if (impl_->cmd.texture) {
      wgpuTextureRelease(impl_->cmd.texture);
      impl_->cmd.texture = nullptr;
    }
    return RErr::Ok;
  }

  // Test-only seam: encode a copy of the just-rendered offscreen target into a
  // mapped buffer. Gated by JS flags so normal runs never pay for the copy. A
  // capture_requested false -> true transition is consumed here, so captures
  // are repeatable (no one-capture-per-page latch).
  WGPUTexture copy_source = impl_->cmd.texture ? impl_->cmd.texture : impl_->readback_texture;
  const uint32_t readback_width = impl_->surface_width;
  const uint32_t readback_height = impl_->surface_height;
  if (impl_->readback_enabled && copy_source && !impl_->readback_pending && readback_width > 0 &&
    readback_height > 0 &&
    EM_ASM_INT({ return window.__triggle_test && window.__triggle_test.capture_requested ? 1 : 0; })) {
    impl_->readback_width = readback_width;
    impl_->readback_height = readback_height;
    impl_->readback_bytes_per_row = (readback_width * 4u + 255u) & ~255u;
    impl_->readback_size = static_cast<uint64_t>(impl_->readback_bytes_per_row) * readback_height;
    if (!impl_->readback_buffer) {
      WGPUBufferDescriptor buffer_desc = WGPU_BUFFER_DESCRIPTOR_INIT;
      buffer_desc.label = {"triggle_readback", WGPU_STRLEN};
      buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
      buffer_desc.size = impl_->readback_size;
      impl_->readback_buffer = wgpuDeviceCreateBuffer(impl_->device, &buffer_desc);
    }
    if (impl_->readback_buffer) {
      WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      source.texture = copy_source;
      source.mipLevel = 0;
      source.origin = WGPU_ORIGIN_3D_INIT;
      source.aspect = WGPUTextureAspect_All;
      WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
      destination.buffer = impl_->readback_buffer;
      destination.layout.offset = 0;
      destination.layout.bytesPerRow = impl_->readback_bytes_per_row;
      destination.layout.rowsPerImage = readback_height;
      WGPUExtent3D extent = WGPU_EXTENT_3D_INIT;
      extent.width = readback_width;
      extent.height = readback_height;
      extent.depthOrArrayLayers = 1;
      wgpuCommandEncoderCopyTextureToBuffer(impl_->cmd.encoder, &source, &destination, &extent);
      impl_->readback_pending = true;
      EM_ASM({
        if (window.__triggle_test) {
          window.__triggle_test.capture_requested = false;
        }
      });
    }
  }

  WGPUCommandBufferDescriptor cmd_desc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
  cmd_desc.label = {"triggle_command_buffer", WGPU_STRLEN};
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(impl_->cmd.encoder, &cmd_desc);
  wgpuCommandEncoderRelease(impl_->cmd.encoder);
  impl_->cmd.encoder = nullptr;
  if (commands) {
    wgpuQueueSubmit(impl_->queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    if (impl_->readback_pending) {
      WGPUQueueWorkDoneCallbackInfo callback_info = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
      callback_info.mode = WGPUCallbackMode_AllowSpontaneous;
      callback_info.callback = Impl::on_readback_submitted;
      callback_info.userdata1 = impl_.get();
      wgpuQueueOnSubmittedWorkDone(impl_->queue, callback_info);
    }
  } else {
    impl_->readback_pending = false;
  }
  if (impl_->cmd.view) {
    wgpuTextureViewRelease(impl_->cmd.view);
    impl_->cmd.view = nullptr;
  }
  if (impl_->cmd.texture) {
    wgpuTextureRelease(impl_->cmd.texture);
    impl_->cmd.texture = nullptr;
  }
  return RErr::Ok;
}

RErr WebGPUDevice::cancel(Cmd* cmd) {
  if (cmd != &impl_->cmd || !impl_->cmd_active) {
    return RErr::BadState;
  }
  if (impl_->cmd.pass) {
    if (impl_->cmd.pass_open) {
      wgpuRenderPassEncoderEnd(impl_->cmd.pass);
    }
    wgpuRenderPassEncoderRelease(impl_->cmd.pass);
    impl_->cmd.pass = nullptr;
  }
  if (impl_->cmd.encoder) {
    wgpuCommandEncoderRelease(impl_->cmd.encoder);
    impl_->cmd.encoder = nullptr;
  }
  if (impl_->cmd.view) {
    wgpuTextureViewRelease(impl_->cmd.view);
    impl_->cmd.view = nullptr;
  }
  if (impl_->cmd.texture) {
    wgpuTextureRelease(impl_->cmd.texture);
    impl_->cmd.texture = nullptr;
  }
  impl_->cmd.pipeline = {};
  impl_->cmd.groups[0] = {};
  impl_->cmd.groups[1] = {};
  impl_->cmd.vertex = {};
  impl_->cmd.index = {};
  impl_->cmd.pass_open = false;
  impl_->cmd.broken = false;
  impl_->cmd_active = false;
  return RErr::Ok;
}

RErr WebGPUDevice::present() {
  // No native present on the web: the browser presents when the callback returns.
  return RErr::Ok;
}
