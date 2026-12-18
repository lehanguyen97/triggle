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

template <typename Tag> struct Handle {
  uint32_t raw = 0; // 0 = null; upper 16 bits = generation, lower 16 bits = index
  explicit constexpr operator bool() const {
    return raw != 0;
  }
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
  explicit constexpr operator bool() const {
    return static_cast<bool>(texture);
  }
};

class CopyPass {
public:
  virtual ~CopyPass() = default;
  virtual void upload_buffer(Buffer dst, uint64_t dst_offset, std::span<const std::byte> data) = 0;
  virtual void upload_texture(Texture dst, const TextureRegion& region, std::span<const std::byte> data,
    uint32_t src_row_pitch = 0) = 0; // 0 = tightly packed
  virtual void copy_buffer(Buffer src, uint64_t src_offset, Buffer dst, uint64_t dst_offset, uint64_t size) = 0;
  virtual void copy_texture_to_buffer(Texture src, const TextureRegion& region, Buffer dst, uint64_t dst_offset,
    uint32_t dst_row_pitch = 0) = 0; // 0 = tightly packed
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
  virtual void set_viewport(float x, float y, float width, float height, float min_depth = 0.0f,
    float max_depth = 1.0f) = 0;
  virtual void set_scissor(int32_t x, int32_t y, uint32_t width, uint32_t height) = 0;
  virtual void draw(uint32_t vertex_count, uint32_t instance_count = 1, uint32_t first_vertex = 0,
    uint32_t first_instance = 0) = 0;
  virtual void draw_indexed(uint32_t index_count, uint32_t instance_count = 1, uint32_t first_index = 0,
    int32_t vertex_offset = 0, uint32_t first_instance = 0) = 0;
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
  virtual Backend backend() const = 0;
  virtual void tick() = 0; // poll fences/readbacks, retire deferred destroys, pump WebGPU events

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
  virtual void destroy(Readback readback) = 0; // cancels unconsumed readback; poll_readback retires on Ready or Failed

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
