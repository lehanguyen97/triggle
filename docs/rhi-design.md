# RHI design (normative v2)

Reusable C++20 rendering hardware interface (`namespace rhi`) targeting **Vulkan**
and **WebGPU** with zero Asyncify/JSPI. Consumers include only `rhi/rhi.h`;
backends (`rhi/vulkan/`, `rhi/webgpu/`) own all native/browser API types.

RHI is mechanism, not policy: game- or asset-specific concepts (e.g. glTF
`doubleSided`, fixed 2-group seating charts, hardcoded UBO slots, shading-model
presets) belong in consumer renderers, not in `rhi.h`. New RHI surface area is
added only for new GPU capabilities (e.g. bindless resource tables, indirect
draw, MSAA resolve), never for a new look.

## 1. Types & Handles

```cpp
// src/rhi/rhi.h
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

struct SDL_Window;

namespace rhi {

inline constexpr uint32_t MAX_BIND_GROUPS = 4;
inline constexpr uint32_t MAX_PUSH_UNIFORM_SIZE = 128;
inline constexpr uint32_t SPIRV_MAGIC = 0x07230203u;

enum class Backend : uint8_t {
  Vulkan,
  WebGPU,
};

template <typename Tag>
struct Handle {
  uint32_t raw = 0; // 0 = null; upper 16 bits = generation, lower 16 bits = index
  explicit constexpr operator bool() const { return raw != 0; }
  constexpr bool operator==(const Handle&) const = default;
};

struct SurfaceTag {};
struct BufferTag {};
struct TextureTag {};
struct SamplerTag {};
struct ShaderTag {};
struct BindGroupLayoutTag {};
struct BindGroupTag {};
struct GraphicsPipelineTag {};
struct ComputePipelineTag {};
struct FenceTag {};
struct ReadbackTag {};

using Surface = Handle<SurfaceTag>;
using Buffer = Handle<BufferTag>;
using Texture = Handle<TextureTag>;
using Sampler = Handle<SamplerTag>;
using Shader = Handle<ShaderTag>;
using BindGroupLayout = Handle<BindGroupLayoutTag>;
using BindGroup = Handle<BindGroupTag>;
using GraphicsPipeline = Handle<GraphicsPipelineTag>;
using ComputePipeline = Handle<ComputePipelineTag>;
using Fence = Handle<FenceTag>;
using Readback = Handle<ReadbackTag>;

enum class Error : int32_t {
  Ok = 0,
  BadHandle = -1,
  BadState = -2,
  Unsupported = -3,
  OutOfMemory = -4,
  DeviceLost = -5,
};

enum class ReadbackStatus : uint8_t {
  Pending,
  Ready,     // on_data was invoked; handle retired
  Failed,    // GPU/map error; handle retired
  BadHandle, // null, stale, or unsubmitted handle
};

enum class Format : uint8_t {
  Undefined,
  RGBA8_UNORM,
  RGBA8_SRGB,
  BGRA8_UNORM,
  BGRA8_SRGB,
  RGBA16F,
  R32F,
  D32F,
  D24_S8,
  BC7_SRGB,
};

enum class BufferUsage : uint32_t {
  None = 0,
  Vertex = 1u << 0,
  Index = 1u << 1,
  Uniform = 1u << 2,
  Storage = 1u << 3,
  CopySrc = 1u << 4,
  CopyDst = 1u << 5,
  Indirect = 1u << 6,
};

constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) {
  return static_cast<BufferUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr BufferUsage operator&(BufferUsage a, BufferUsage b) {
  return static_cast<BufferUsage>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

enum class TextureUsage : uint32_t {
  None = 0,
  Sampled = 1u << 0,
  Storage = 1u << 1,
  ColorTarget = 1u << 2,
  DepthStencil = 1u << 3,
  CopySrc = 1u << 4,
  CopyDst = 1u << 5,
};

constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) {
  return static_cast<TextureUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr TextureUsage operator&(TextureUsage a, TextureUsage b) {
  return static_cast<TextureUsage>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

enum class ShaderStage : uint32_t {
  None = 0,
  Vertex = 1u << 0,
  Fragment = 1u << 1,
  Compute = 1u << 2,
};

constexpr ShaderStage operator|(ShaderStage a, ShaderStage b) {
  return static_cast<ShaderStage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr ShaderStage operator&(ShaderStage a, ShaderStage b) {
  return static_cast<ShaderStage>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

enum class Filter : uint8_t {
  Nearest,
  Linear,
};

enum class MipmapMode : uint8_t {
  None,
  Nearest,
  Linear,
};

enum class AddressMode : uint8_t {
  ClampToEdge,
  Repeat,
  MirrorRepeat,
};

enum class CompareOp : uint8_t {
  Never,
  Less,
  Equal,
  LessEqual,
  Greater,
  NotEqual,
  GreaterEqual,
  Always,
};

enum class LoadOp : uint8_t {
  Load,
  Clear,
  DontCare,
};

enum class StoreOp : uint8_t {
  Store,
  Discard,
};

enum class IndexType : uint8_t {
  Uint16,
  Uint32,
};

enum class Topology : uint8_t {
  TriangleList,
  TriangleStrip,
  LineList,
  PointList,
};

enum class CullMode : uint8_t {
  None,
  Front,
  Back,
};

enum class FrontFace : uint8_t {
  CCW,
  CW,
};

enum class FillMode : uint8_t {
  Fill,
  Line,
};

enum class VertexFormat : uint8_t {
  Float32,
  Float32x2,
  Float32x3,
  Float32x4,
  Uint32,
  Uint32x2,
  Uint32x4,
  Unorm8x4,
};

enum class VertexStepMode : uint8_t {
  Vertex,
  Instance,
};

enum class BlendFactor : uint8_t {
  Zero,
  One,
  SrcColor,
  OneMinusSrcColor,
  SrcAlpha,
  OneMinusSrcAlpha,
  DstColor,
  OneMinusDstColor,
  DstAlpha,
  OneMinusDstAlpha,
};

enum class BlendOp : uint8_t {
  Add,
  Subtract,
  ReverseSubtract,
  Min,
  Max,
};

enum class TextureDimension : uint8_t {
  D2,
  D2Array,
  Cube,
  D3,
};

enum class BindingType : uint8_t {
  UniformBuffer,
  UniformBufferDynamic,
  StorageBuffer,
  StorageBufferReadOnly,
  SampledTexture,
  Sampler,
  StorageTexture,
};

enum class TextureSampleType : uint8_t {
  Float,
  UnfilterableFloat,
  Depth,
  Sint,
  Uint,
};

enum class SamplerBindingType : uint8_t {
  Filtering,
  NonFiltering,
  Comparison,
};

enum class StorageAccess : uint8_t {
  WriteOnly,
  ReadOnly,
  ReadWrite,
};

using DeviceErrorFn = std::function<void(Error, std::string_view)>;

struct DeviceDesc {
  bool enable_validation = true;
  const char* app_name = nullptr;
  DeviceErrorFn on_error{};
};

struct BufferDesc {
  uint64_t size = 0;
  BufferUsage usage = BufferUsage::None;
  const char* debug_name = nullptr;
};

struct TextureDesc {
  Format format = Format::Undefined;
  TextureDimension dimension = TextureDimension::D2;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t depth_or_layers = 1;
  uint32_t mip_levels = 1;
  uint32_t sample_count = 1;
  TextureUsage usage = TextureUsage::None;
  const char* debug_name = nullptr;
};

struct SamplerDesc {
  Filter min_filter = Filter::Linear;
  Filter mag_filter = Filter::Linear;
  MipmapMode mipmap_mode = MipmapMode::Linear;
  AddressMode address_u = AddressMode::ClampToEdge;
  AddressMode address_v = AddressMode::ClampToEdge;
  AddressMode address_w = AddressMode::ClampToEdge;
  float max_anisotropy = 1.0f;
  bool compare_enable = false;
  CompareOp compare_op = CompareOp::Less;
  float min_lod = 0.0f;
  float max_lod = 32.0f;
};

struct ShaderDesc {
  std::span<const std::byte> code{}; // SPIR-V on Vulkan (SPIRV_MAGIC header), UTF-8 WGSL on WebGPU
};

struct BindingDesc {
  uint32_t binding = 0;
  BindingType type = BindingType::UniformBuffer;
  ShaderStage visibility = ShaderStage::None;
  TextureDimension texture_dim = TextureDimension::D2;
  TextureSampleType sample_type = TextureSampleType::Float;
  SamplerBindingType sampler_type = SamplerBindingType::Filtering;
  Format storage_format = Format::Undefined;
  StorageAccess storage_access = StorageAccess::WriteOnly;
};

struct BindGroupLayoutDesc {
  std::span<const BindingDesc> entries{};
  const char* debug_name = nullptr;
};

struct BindGroupEntry {
  uint32_t binding = 0;
  Buffer buffer{};
  uint64_t offset = 0;
  uint64_t size = 0; // 0 = from offset to end of buffer
  Texture texture{};
  Sampler sampler{};
};

struct BindGroupDesc {
  BindGroupLayout layout{};
  std::span<const BindGroupEntry> entries{};
  const char* debug_name = nullptr;
};

struct BlendState {
  bool enabled = false;
  BlendFactor src_color = BlendFactor::One;
  BlendFactor dst_color = BlendFactor::Zero;
  BlendOp color_op = BlendOp::Add;
  BlendFactor src_alpha = BlendFactor::One;
  BlendFactor dst_alpha = BlendFactor::Zero;
  BlendOp alpha_op = BlendOp::Add;
  uint8_t write_mask = 0xFu; // bit 0=R, 1=G, 2=B, 3=A
};

struct ColorTargetDesc {
  Format format = Format::Undefined;
  BlendState blend{};
};

struct DepthStencilDesc {
  Format format = Format::Undefined; // Undefined disables depth/stencil attachment
  bool depth_test = false;
  bool depth_write = false;
  CompareOp depth_compare = CompareOp::Less;
  float depth_bias = 0.0f;
  float depth_bias_slope = 0.0f;
};

struct RasterDesc {
  Topology topology = Topology::TriangleList;
  CullMode cull = CullMode::Back;
  FrontFace front_face = FrontFace::CCW;
  FillMode fill = FillMode::Fill;
};

struct VertexAttribute {
  uint32_t location = 0;
  VertexFormat format = VertexFormat::Float32x3;
  uint32_t offset = 0;
};

struct VertexBufferLayout {
  uint32_t stride = 0;
  VertexStepMode step_mode = VertexStepMode::Vertex;
  std::span<const VertexAttribute> attributes{};
};

struct GraphicsPipelineDesc {
  Shader vertex_shader{};
  const char* vertex_entry = "main";
  Shader fragment_shader{};
  const char* fragment_entry = "main";
  std::span<const BindGroupLayout> bind_group_layouts{};
  uint32_t push_uniform_size = 0; // <= MAX_PUSH_UNIFORM_SIZE; >0 reserves WebGPU @group(3) @binding(0)
  ShaderStage push_uniform_stages = ShaderStage::None;
  std::span<const VertexBufferLayout> vertex_layouts{};
  std::span<const ColorTargetDesc> color_targets{};
  DepthStencilDesc depth_stencil{};
  RasterDesc raster{};
  uint32_t sample_count = 1;
  const char* debug_name = nullptr;
};

struct ComputePipelineDesc {
  Shader compute_shader{};
  const char* entry = "main";
  std::span<const BindGroupLayout> bind_group_layouts{};
  uint32_t push_uniform_size = 0; // <= MAX_PUSH_UNIFORM_SIZE; >0 reserves WebGPU @group(3) @binding(0)
  const char* debug_name = nullptr;
};

struct ColorAttachment {
  Texture texture{};
  LoadOp load_op = LoadOp::Clear;
  StoreOp store_op = StoreOp::Store;
  float clear_color[4] = {0.0f, 0.0f, 0.0f, 1.0f};
};

struct DepthAttachment {
  Texture texture{}; // null = no depth attachment
  LoadOp depth_load_op = LoadOp::Clear;
  StoreOp depth_store_op = StoreOp::Discard;
  float clear_depth = 1.0f;
  LoadOp stencil_load_op = LoadOp::DontCare;
  StoreOp stencil_store_op = StoreOp::Discard;
  uint32_t clear_stencil = 0;
};

struct RenderPassDesc {
  std::span<const ColorAttachment> color_attachments{};
  DepthAttachment depth_attachment{};
};

struct TextureRegion {
  uint32_t mip_level = 0;
  uint32_t array_layer = 0;
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t z = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t depth = 1;
};

struct SwapchainImage {
  Texture texture{}; // null = resize/hidden/0-size; caller cancels cmd, resizes surface, skips frame
  uint32_t width = 0;
  uint32_t height = 0;
  Format format = Format::Undefined;
  explicit constexpr operator bool() const { return static_cast<bool>(texture); }
};

class CopyPass {
 public:
  virtual ~CopyPass() = default;
  virtual void upload_buffer(Buffer dst, uint64_t dst_offset, std::span<const std::byte> data) = 0;
  virtual void upload_texture(Texture dst, const TextureRegion& region, std::span<const std::byte> data, uint32_t src_row_pitch = 0) = 0; // 0 = tightly packed
  virtual void copy_buffer(Buffer src, uint64_t src_offset, Buffer dst, uint64_t dst_offset, uint64_t size) = 0;
  virtual void copy_texture_to_buffer(Texture src, const TextureRegion& region, Buffer dst, uint64_t dst_offset, uint32_t dst_row_pitch = 0) = 0; // 0 = tightly packed
  virtual Readback readback_buffer(Buffer src, uint64_t src_offset, uint64_t size) = 0;
  virtual void end() = 0;
};

class RenderPass {
 public:
  virtual ~RenderPass() = default;
  virtual void bind_pipeline(GraphicsPipeline pipeline) = 0; // resets bound groups for this pass
  virtual void bind_group(uint32_t set, BindGroup group, std::span<const uint32_t> dynamic_offsets = {}) = 0;
  virtual void push_uniform(std::span<const std::byte> data) = 0;
  virtual void bind_vertex_buffer(uint32_t slot, Buffer buffer, uint64_t offset = 0) = 0;
  virtual void bind_index_buffer(Buffer buffer, IndexType type, uint64_t offset = 0) = 0;
  virtual void set_viewport(float x, float y, float width, float height, float min_depth = 0.0f, float max_depth = 1.0f) = 0;
  virtual void set_scissor(int32_t x, int32_t y, uint32_t width, uint32_t height) = 0;
  virtual void draw(uint32_t vertex_count, uint32_t instance_count = 1, uint32_t first_vertex = 0, uint32_t first_instance = 0) = 0;
  virtual void draw_indexed(uint32_t index_count, uint32_t instance_count = 1, uint32_t first_index = 0, int32_t vertex_offset = 0, uint32_t first_instance = 0) = 0;
  virtual void end() = 0;
};

class ComputePass {
 public:
  virtual ~ComputePass() = default;
  virtual void bind_pipeline(ComputePipeline pipeline) = 0; // resets bound groups for this pass
  virtual void bind_group(uint32_t set, BindGroup group, std::span<const uint32_t> dynamic_offsets = {}) = 0;
  virtual void push_uniform(std::span<const std::byte> data) = 0;
  virtual void dispatch(uint32_t groups_x, uint32_t groups_y = 1, uint32_t groups_z = 1) = 0;
  virtual void end() = 0;
};

class CommandBuffer {
 public:
  virtual ~CommandBuffer() = default;
  virtual SwapchainImage acquire_swapchain(Surface surface) = 0;
  virtual CopyPass* begin_copy_pass() = 0;
  virtual RenderPass* begin_render_pass(const RenderPassDesc& desc) = 0;
  virtual ComputePass* begin_compute_pass() = 0;
};

using ReadbackFn = std::function<void(std::span<const std::byte>)>;

class Device {
 public:
  virtual ~Device() = default;
  virtual Backend backend() const = 0; // constant for device lifetime
  virtual void tick() = 0;             // post-init housekeeping: poll fences/readbacks, retire destroys, pump WebGPU events

  virtual Surface create_surface(SDL_Window* window) = 0;
  virtual Error resize_surface(Surface surface, uint32_t width, uint32_t height) = 0;
  virtual Format surface_format(Surface surface) const = 0;
  virtual void destroy(Surface surface) = 0;

  virtual Buffer create_buffer(const BufferDesc& desc) = 0;
  virtual Texture create_texture(const TextureDesc& desc) = 0;
  virtual Sampler create_sampler(const SamplerDesc& desc) = 0;
  virtual Shader create_shader(const ShaderDesc& desc) = 0;
  virtual BindGroupLayout create_bind_group_layout(const BindGroupLayoutDesc& desc) = 0;
  virtual BindGroup create_bind_group(const BindGroupDesc& desc) = 0;
  virtual GraphicsPipeline create_graphics_pipeline(const GraphicsPipelineDesc& desc) = 0;
  virtual ComputePipeline create_compute_pipeline(const ComputePipelineDesc& desc) = 0;

  virtual void destroy(Buffer buffer) = 0;
  virtual void destroy(Texture texture) = 0;
  virtual void destroy(Sampler sampler) = 0;
  virtual void destroy(Shader shader) = 0;
  virtual void destroy(BindGroupLayout layout) = 0;
  virtual void destroy(BindGroup group) = 0;
  virtual void destroy(GraphicsPipeline pipeline) = 0;
  virtual void destroy(ComputePipeline pipeline) = 0;
  virtual void destroy(Readback readback) = 0; // cancels an unconsumed readback; poll_readback retires on Ready or Failed

  virtual CommandBuffer* acquire_command_buffer() = 0;
  virtual Fence submit(CommandBuffer* cmd) = 0; // presents any swapchain image acquired by cmd
  virtual Error cancel(CommandBuffer* cmd) = 0;
  virtual bool is_signaled(Fence fence) const = 0;
  virtual void release(Fence fence) = 0;
  virtual ReadbackStatus poll_readback(Readback readback, ReadbackFn on_data) = 0;
};

struct Bootstrap;

using DeviceReadyFn = std::function<void(std::unique_ptr<Device>)>;

Bootstrap* create_device_async(const DeviceDesc& desc, DeviceReadyFn on_ready, DeviceErrorFn on_error);
void poll_bootstrap(Bootstrap* bootstrap);
void destroy_bootstrap(Bootstrap* bootstrap);

} // namespace rhi
```

## 2. Lifecycle & App Integration

### 2.1 Async bootstrap outside `Device`

`Device` has no `init()` method and no readiness state enum (`Idle`/`Pending`/`Ready`/`Failed`).
Once `on_ready` delivers `std::unique_ptr<Device>`, the device is guaranteed ready for its entire
lifetime.

- **Vulkan** builds the instance, physical device, logical device, queue, and VMA allocator
  synchronously and invokes `on_ready` (or `on_error`) before `create_device_async` returns.
- **WebGPU** chains `wgpuInstanceRequestAdapter -> wgpuAdapterRequestDevice` using
  `WGPUCallbackMode_AllowSpontaneous` (zero Asyncify/JSPI). `poll_bootstrap` pumps instance events
  until `on_ready` or `on_error` fires.
- `destroy_bootstrap` is idempotent and safe to call after settlement or to abort an in-flight
  bootstrap on early quit (suppressing late callbacks).

### 2.2 App loop phase swap (`SDL_MAIN_USE_CALLBACKS`)

Hold a phase function pointer `tick_fn` on the application state initialized to `tick_boot`.
`on_ready` creates the `Surface` and GPU resources, destroys the bootstrap token, and swaps
`tick_fn` to `tick_frame`. The hot path (`tick_frame`) never branches on device readiness.

```cpp
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <memory>
#include "rhi/rhi.h"

struct SdlApp;
using TickFn = SDL_AppResult (*)(SdlApp*);

struct SdlApp {
  SDL_Window* window = nullptr;
  rhi::Bootstrap* bootstrap = nullptr;
  std::unique_ptr<rhi::Device> device{};
  rhi::Surface surface{};
  TickFn tick_fn = nullptr;
  bool boot_failed = false;
  uint32_t pending_w = 0;
  uint32_t pending_h = 0;
};

static SDL_AppResult tick_boot(SdlApp* app) {
  if (app->boot_failed) {
    return SDL_APP_FAILURE;
  }
  rhi::poll_bootstrap(app->bootstrap);
  return SDL_APP_CONTINUE;
}

static SDL_AppResult tick_frame(SdlApp* app) {
  app->device->tick();

  if (app->pending_w > 0 && app->pending_h > 0) {
    app->device->resize_surface(app->surface, app->pending_w, app->pending_h);
    app->pending_w = 0;
    app->pending_h = 0;
  }

  rhi::CommandBuffer* cmd = app->device->acquire_command_buffer();
  if (!cmd) {
    return SDL_APP_FAILURE;
  }

  rhi::SwapchainImage swap = cmd->acquire_swapchain(app->surface);
  if (!swap) {
    app->device->cancel(cmd);
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(app->window, &w, &h);
    if (w > 0 && h > 0) {
      app->device->resize_surface(app->surface, static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    }
    return SDL_APP_CONTINUE;
  }

  rhi::ColorAttachment color{};
  color.texture = swap.texture;
  color.load_op = rhi::LoadOp::Clear;
  color.store_op = rhi::StoreOp::Store;
  color.clear_color[0] = 0.08f;
  color.clear_color[1] = 0.10f;
  color.clear_color[2] = 0.14f;
  color.clear_color[3] = 1.0f;

  rhi::RenderPassDesc pass_desc{};
  pass_desc.color_attachments = std::span<const rhi::ColorAttachment>(&color, 1);

  rhi::RenderPass* pass = cmd->begin_render_pass(pass_desc);
  pass->end();

  rhi::Fence fence = app->device->submit(cmd);
  app->device->release(fence);
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[]) {
  (void)argc;
  (void)argv;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    return SDL_APP_FAILURE;
  }

  auto* app = new SdlApp{};
  app->window = SDL_CreateWindow("app", 800, 600, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
  if (!app->window) {
    delete app;
    return SDL_APP_FAILURE;
  }
  app->tick_fn = &tick_boot;

  rhi::DeviceDesc desc{};
  desc.enable_validation = true;
  desc.app_name = "app";

  app->bootstrap = rhi::create_device_async(
      desc,
      [app](std::unique_ptr<rhi::Device> dev) {
        app->device = std::move(dev);
        app->surface = app->device->create_surface(app->window);
        rhi::destroy_bootstrap(app->bootstrap);
        app->bootstrap = nullptr;
        app->tick_fn = &tick_frame;
      },
      [app](rhi::Error err, std::string_view msg) {
        std::fprintf(stderr, "RHI boot failed (%d): %.*s\n", static_cast<int>(err), static_cast<int>(msg.size()), msg.data());
        app->boot_failed = true;
      });

  *appstate = app;
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
  auto* app = static_cast<SdlApp*>(appstate);
  if (event->type == SDL_EVENT_QUIT) {
    return SDL_APP_SUCCESS;
  }
  if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(app->window, &w, &h);
    app->pending_w = w > 0 ? static_cast<uint32_t>(w) : 0u;
    app->pending_h = h > 0 ? static_cast<uint32_t>(h) : 0u;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
  auto* app = static_cast<SdlApp*>(appstate);
  return app->tick_fn(app);
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
  (void)result;
  auto* app = static_cast<SdlApp*>(appstate);
  if (!app) {
    return;
  }
  if (app->bootstrap) {
    rhi::destroy_bootstrap(app->bootstrap);
    app->bootstrap = nullptr;
  }
  if (app->device) {
    if (app->surface) {
      app->device->destroy(app->surface);
      app->surface = {};
    }
    app->device.reset();
  }
  if (app->window) {
    SDL_DestroyWindow(app->window);
  }
  delete app;
  SDL_Quit();
}
```

### 2.3 `Device::tick()` and `Surface` lifecycle

- `Device::tick()` is post-init runtime housekeeping only: poll completed fences, advance pending
  `Readback` maps, retire deferred destroys whose referencing fences have signaled, and pump WebGPU
  instance events (`wgpuInstanceProcessEvents`).
- `Surface` is decoupled from `Device`. A device with zero surfaces is valid for compute,
  offscreen rendering, and headless automated tests. Multiple surfaces per device are permitted.
- `surface_format(surface)` returns the configured swapchain `Format` so pipelines target the exact
  surface format without hardcoding `BGRA8_SRGB` vs `RGBA8_SRGB`.

### 2.4 Pass & command state machine

Valid command-buffer sequence (violations trigger validation errors and `Error::BadState` in debug):

```text
acquire_command_buffer
  -> [acquire_swapchain(surface)]
  -> { begin_copy_pass -> copy_ops -> end
     | begin_render_pass -> render_ops -> end
     | begin_compute_pass -> compute_ops -> end }*
  -> submit (presents any acquired swapchain image, returns Fence)
```

Alternatively, `cancel(cmd)` may be called at any point after `acquire_command_buffer` and before
`submit` (after ending any open pass) to abort the command buffer without submitting or presenting.

Invariants:
- At most one pass may be open on a `CommandBuffer` at any time. Opening a second pass or calling
  `submit` while a pass is open is `Error::BadState`.
- `acquire_swapchain` may be called at most once per `Surface` per `CommandBuffer` and must occur
  before any `RenderPass` targeting that swapchain texture.
- `bind_pipeline` on `RenderPass` or `ComputePass` resets bound bind groups for that pass.
- `draw` / `draw_indexed` / `dispatch` use the currently bound pipeline, bind groups, geometry
  buffers, and last `push_uniform` payload.
- `submit(cmd)` presents any swapchain image acquired by `cmd`; there is no separate `present()`.

## 3. Binding & Push-Uniform Invariants

- **General bind groups (`0..3`):** pipelines declare an explicit list of `BindGroupLayout` handles
  (up to `MAX_BIND_GROUPS = 4`). Bindings are fully described by `BindingDesc` (`UniformBuffer`,
  `UniformBufferDynamic`, `StorageBuffer`, `StorageBufferReadOnly`, `SampledTexture`, `Sampler`,
  `StorageTexture`, stage visibility, texture dimension/sample type, sampler binding type, and
  storage texture format/access).
- **Zero runtime bind-group hash cache and zero runtime reflection:** the RHI does not parse WGSL,
  does not reflect SPIR-V at runtime, does not link `libslang`, and does not maintain a global
  bind-group hash cache. Consumers own `BindGroupLayout` and `BindGroup` lifetimes explicitly.
- **Push uniforms (`<= MAX_PUSH_UNIFORM_SIZE`, 128 bytes):**
  - On **Vulkan**, `push_uniform(data)` lowers directly to `vkCmdPushConstants` across
    `push_uniform_stages` (or `VK_SHADER_STAGE_COMPUTE_BIT` in `ComputePass`).
  - On **WebGPU**, when `push_uniform_size > 0`, the backend reserves `@group(3) @binding(0)` for an
    internal per-command dynamic uniform ring buffer. User `bind_group_layouts` on that pipeline are
    therefore limited to sets `0..2` (`size() <= 3`). When `push_uniform_size == 0`, user pipelines
    may occupy all four sets `0..3`.
  - Declaring `push_uniform_size > MAX_PUSH_UNIFORM_SIZE`, passing `data.size() > push_uniform_size`,
    or specifying 4 user `bind_group_layouts` alongside `push_uniform_size > 0` fails pipeline
    creation / validation cleanly (never silently truncates or aliases).
- **Dynamic offsets:** `bind_group(set, group, dynamic_offsets)` works on any user group. Offsets
  match `BindingType::UniformBufferDynamic` entries in ascending `binding` order and must obey the
  portable 256-byte minimum dynamic uniform buffer offset alignment.
- **Offline shader & layout contract:** shaders are compiled offline (e.g. `slangc` emitting `.spv`
  and `.wgsl`) alongside hand-authored C++ layout headers verified by `static_assert`.
  - `Device::backend()` selects which precompiled byte stream is passed in `ShaderDesc{code}`.
  - Source discipline: align `vec3` fields to 16 bytes with explicit padding; never sample with
    implicit derivatives after non-uniform `discard` (use explicit LOD); keep depth sampling and
    comparison sampling as distinct `TextureSampleType::Depth` + `SamplerBindingType::Comparison`
    layout facts.

## 4. Frame Extension Point

When a consumer grows past a small fixed pass sequence (e.g. shadow + main + post-processing) or
needs transient attachment aliasing, promote recording to a thin consumer-side `PassNode` list
without changing `rhi.h` or the backends:

```cpp
struct PassNode {
  rhi::RenderPassDesc desc{};
  rhi::Texture reads[4]{};
  uint32_t read_count = 0;
  rhi::Texture writes[2]{};
  uint32_t write_count = 0;
};
```

Promotion rule: keep direct `CommandBuffer` recording while the pass list is static and small;
introduce `FrameGraph::compile(std::span<const PassNode>)` (topo-sort by reads/writes, cull
unreferenced passes, alias transient targets) only when a 3rd dependent pass or transient aliasing
justifies it.

## 5. Backend Mapping Table (normative)

| RHI v2 | Vulkan (`rhi/vulkan`) | WebGPU (`rhi/webgpu`, Dawn / emdawnwebgpu) |
|---|---|---|
| `create_device_async` / `poll_bootstrap` | Synchronous `vkCreateInstance`, physical/logical `vkCreateDevice`, VMA init -> immediate `on_ready` | `wgpuInstanceRequestAdapter` -> `wgpuAdapterRequestDevice` (`WGPUCallbackMode_AllowSpontaneous`), pumped by `wgpuInstanceProcessEvents` |
| `create_surface` / `resize_surface` | `SDL_Vulkan_CreateSurface`, `vkCreateSwapchainKHR` (recreated on resize) | `wgpuInstanceCreateSurface` (canvas/native), `wgpuSurfaceConfigure` |
| `create_buffer` / `create_texture` / `create_sampler` | VMA `vmaCreateBuffer` / `vmaCreateImage` + `vkCreateImageView`, `vkCreateSampler` | `wgpuDeviceCreateBuffer`, `wgpuDeviceCreateTexture` + default view, `wgpuDeviceCreateSampler` |
| `create_shader` | Validate `SPIRV_MAGIC` (`0x07230203`), `vkCreateShaderModule` | Validate UTF-8 WGSL, `wgpuDeviceCreateShaderModule` |
| `create_bind_group_layout` / `create_bind_group` | `vkCreateDescriptorSetLayout`, pooled `vkAllocateDescriptorSets` + `vkUpdateDescriptorSets` | `wgpuDeviceCreateBindGroupLayout`, `wgpuDeviceCreateBindGroup` |
| `create_graphics_pipeline` / `create_compute_pipeline` | `vkCreatePipelineLayout` (sets + push-constant range), `vkCreateGraphicsPipelines` (dynamic rendering) / `vkCreateComputePipelines` | `wgpuDeviceCreatePipelineLayout` (+ internal `@group(3)` if `push_uniform_size > 0`), `wgpuDeviceCreateRenderPipeline` / `wgpuDeviceCreateComputePipeline` |
| `CopyPass::upload_buffer` | Frame staging ring + `vkCmdCopyBuffer` | Staging / `wgpuQueueWriteBuffer` (4-byte alignment absorbed inside) |
| `CopyPass::upload_texture` | Frame staging ring + `vkCmdCopyBufferToImage` | `wgpuQueueWriteTexture` or staging copy (256-byte row pitch padded inside) |
| `CopyPass::copy_buffer` / `copy_texture_to_buffer` | `vkCmdCopyBuffer` / `vkCmdCopyImageToBuffer` | `wgpuCommandEncoderCopyBufferToBuffer` / `wgpuCommandEncoderCopyTextureToBuffer` |
| `CopyPass::readback_buffer` + `poll_readback` | Host-visible readback buffer + `vkCmdCopyBuffer`; `poll_readback` returns `ReadbackStatus`, invokes `on_data` on `Ready`, retires handle on `Ready`/`Failed` | `MAP_READ \| COPY_DST` buffer + copy; after submit, `wgpuBufferMapAsync` (`AllowSpontaneous`); `poll_readback` returns `ReadbackStatus`, invokes `on_data` and unmaps on `Ready`, retires handle on `Ready`/`Failed` |
| `RenderPass` (`begin_render_pass`, `draw*`, `end`) | `vkCmdBeginRendering` / `vkCmdDraw` / `vkCmdDrawIndexed` / `vkCmdEndRendering` | `wgpuCommandEncoderBeginRenderPass` / `wgpuRenderPassEncoderDraw*` / `wgpuRenderPassEncoderEnd` |
| `ComputePass` (`begin_compute_pass`, `dispatch`, `end`) | `vkCmdBindPipeline` / `vkCmdDispatch` | `wgpuCommandEncoderBeginComputePass` / `wgpuComputePassEncoderDispatchWorkgroups` / `wgpuComputePassEncoderEnd` |
| `bind_group(set, group, dynamic_offsets)` | `vkCmdBindDescriptorSets` with dynamic offsets | `wgpuRenderPassEncoderSetBindGroup` / `wgpuComputePassEncoderSetBindGroup` |
| `push_uniform(data)` | `vkCmdPushConstants` | Write to per-command dynamic uniform ring + bind internal `@group(3) @binding(0)` with dynamic offset |
| `submit(cmd)` + `Fence` | `vkQueueSubmit2` signaling fence + `vkQueuePresentKHR` if swapchain image acquired | `wgpuQueueSubmit` + `wgpuQueueOnSubmittedWorkDone` (`AllowSpontaneous`); browser presents on callback return, native calls `wgpuSurfacePresent` |
| `Device::tick()` | Check signaled fences, retire deletion queue | `wgpuInstanceProcessEvents`, check completed work/readbacks, retire deletion queue |
| Barriers & layout transitions | Automatic `vkCmdPipelineBarrier2` tracked per-resource between passes and before present | Implicit in WebGPU |

Normative backend constraints:
- Vulkan `SHALL NOT` enable `descriptorIndexing` or `bufferDeviceAddress` in base v2 paths; a
  future bindless extension enables them explicitly behind a capability flag.
- Neither backend `SHALL` block on GPU completion inside `poll_readback` or `Device::tick()` (no
  Asyncify, no JSPI, no hidden `vkDeviceWaitIdle` during normal frame execution).

## 6. Errors, Validation & Lifetime

- **Generational handles:** every `Handle<Tag>` packs a 16-bit generation (upper) and 16-bit slot
  index (lower), with `0` reserved as null. Use of a stale or null handle returns
  `Error::BadHandle` (or a null handle / debug validation error) and never aliases a recycled slot.
- **Deferred destruction:** `destroy(handle)` immediately invalidates the caller's handle generation
  and enqueues the underlying GPU object into a deletion queue tagged with the latest submitted
  fence. Objects are freed inside `Device::tick()` once that fence signals, and drained on
  `~Device()`.
- **Swapchain recovery:** if `cmd->acquire_swapchain(surface)` returns an empty `SwapchainImage`
  (`!swap`), the surface is out-of-date, hidden, or zero-sized. The caller `SHALL` call
  `device->cancel(cmd)`, call `device->resize_surface(surface, w, h)` when dimensions are positive,
  and skip the frame. `submit` `SHALL` tolerate `VK_SUBOPTIMAL_KHR` on present without treating it
  as a fatal error.
- **Shader validation:** on Vulkan, `create_shader` checks `code.size() >= 4`, 4-byte alignment,
  and the little-endian `SPIRV_MAGIC` (`0x07230203`) header; mismatch returns a null `Shader`
  (never passes WGSL to Vulkan). On WebGPU, `create_shader` validates non-empty UTF-8 WGSL and
  rejects binary SPIR-V magic with a null `Shader`.
- **Fail closed, never silently downgrade:** unsupported `Format`, usage bit combinations, sample
  counts, or bind-group/push-uniform limits fail with `Error::Unsupported` / `Error::BadState` /
  null handle.
- **Debug validation:** when `DeviceDesc::enable_validation` is true, Vulkan enables
  `VK_LAYER_KHRONOS_validation` (+ synchronization validation) and WebGPU routes uncaptured error
  and device-lost callbacks to stderr.
