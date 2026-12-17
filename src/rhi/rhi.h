#pragma once

#include <cstddef>
#include <cstdint>

constexpr uint32_t RHI_CMD_VERSION = 2;

template <typename Tag> struct RHandle {
  uint32_t raw = 0;
  explicit constexpr operator bool() const {
    return raw != 0;
  }
  constexpr bool operator==(const RHandle&) const = default;
};

struct RBufferTag {};
struct RTextureTag {};
struct RSamplerTag {};
struct RShaderTag {};
struct RPipelineTag {};
struct RGroupTag {};

// 0 = null; upper 16 bits = generation, lower 16 bits = index.
using RBufferHandle = RHandle<RBufferTag>;
using RTextureHandle = RHandle<RTextureTag>;
using RSamplerHandle = RHandle<RSamplerTag>;
using RShaderHandle = RHandle<RShaderTag>;
using RPipelineHandle = RHandle<RPipelineTag>;
using RGroupHandle = RHandle<RGroupTag>;

struct RGroupResource {
  uint32_t raw = 0;
  constexpr RGroupResource() = default;
  constexpr RGroupResource(RBufferHandle handle) : raw(handle.raw) {}
  constexpr RGroupResource(RTextureHandle handle) : raw(handle.raw) {}
  constexpr RGroupResource(RSamplerHandle handle) : raw(handle.raw) {}
  explicit constexpr operator bool() const {
    return raw != 0;
  }
  constexpr bool operator==(const RGroupResource&) const = default;
};

struct RResourceHandle {
  uint32_t raw = 0;
  constexpr RResourceHandle() = default;
  explicit constexpr RResourceHandle(uint32_t raw_value) : raw(raw_value) {}
  template <typename Tag> constexpr RResourceHandle(RHandle<Tag> handle) : raw(handle.raw) {}
  explicit constexpr operator bool() const {
    return raw != 0;
  }
  constexpr bool operator==(const RResourceHandle&) const = default;
};

enum class RDeviceState : uint8_t { Idle, Pending, Ready, Failed };
enum class RUse : uint8_t { Vertex = 1, Index = 2, Uniform = 4, Storage = 8 }; // Storage reserved (future bindless)
enum class RFmt : uint8_t {
  RGBA8_SRGB,
  RGBA8_UNORM,
  D32F,
  RGBA16F, /*HDR deferred*/
  BC7_SRGB /*deferred*/
};
enum class RLoad : uint8_t { Clear, Load, DontCare };
enum class RStore : uint8_t { Store, Discard };
enum class RErr : int32_t { Ok = 0, BadHandle = -1, BadState = -2, OOM = -3, DeviceLost = -4 };
enum class RFilter : uint8_t { Nearest, Linear };
enum class RMip : uint8_t { None, Nearest, Linear };
enum class RWrap : uint8_t { Clamp, Repeat };
enum class RCompare : uint8_t { None, Less };

struct RBufferDesc {
  size_t size;
  RUse use;
  bool host_visible;
};

struct RTextureDesc {
  RFmt fmt;
  uint32_t w, h;
  uint8_t mips;
  bool sampled, target, depth;
};

struct RShaderBlob {
  const uint8_t* spv;
  size_t spv_size; // Vulkan backend
  const uint8_t* wgsl;
  size_t wgsl_size; // WebGPU backend
  const char* vs_entry;
  const char* fs_entry; // "main"
};

struct RVertexAttr {
  uint8_t slot;
  uint8_t fmt; // fmt: 0=F32,1=F32x2,2=F32x3,3=F32x4
};

struct RSamplerDesc {
  RFilter min, mag;
  RMip mip;
  RWrap wrap_u, wrap_v;
  uint8_t aniso;
  RCompare compare;
};

struct RPipelineDesc {
  RShaderHandle shader;
  uint32_t stride;
  RVertexAttr attrs[8];
  uint8_t attr_count;
  bool depth_test;
  bool depth_write;
  uint8_t cull;      /*0 none 1 front 2 back*/
  bool blend;        /*one premul preset*/
  bool double_sided; /*glTF prop, disables cull when true*/
};

// Typed layout facts (Frieda-style sidecar, no runtime reflection).
// ONLY explicit layout. No default; create_shader REQUIRES layout.
enum class RSample : uint8_t { FilterableFloat = 0, UnfilterableFloat, Depth, UInt, SInt };
enum class RSampler : uint8_t { Filtering = 0, NonFiltering, Comparison, None /*samplerless*/ };

struct RSlot {
  uint8_t dim; /*2=2D only; Cube/Array deferred*/
  RSample sample;
  RSampler sampler;
};

struct RGroupLayout {
  uint8_t slot_count;
  RSlot slots[4]; /*max 4 sampled slots*/
};

struct RShaderLayout {
  RGroupLayout groups[2]; /*[0]=vertex/global, [1]=fragment/material*/
};

struct RPassDesc {
  RTextureHandle color; /*null=swapchain*/
  RTextureHandle depth; /*null=none*/
  RLoad load_c, load_d;
  RStore store_c, store_d;
  float clear_c[4];
  float clear_d;
};

struct RClear {
  float c[4];
  float d;
};

class Device {
public:
  virtual ~Device() = default;

  virtual RDeviceState state() const = 0;
  virtual void tick() {}
  virtual RErr init(void* sdl_window) = 0;         // creates instance/device/swapchain
  virtual RErr resize(uint32_t w, uint32_t h) = 0; // recreates targets; MAY stall
  virtual RBufferHandle create_buffer(const RBufferDesc&) = 0;
  virtual RTextureHandle create_texture(const RTextureDesc&) = 0;
  virtual RSamplerHandle create_sampler(const RSamplerDesc&) = 0;
  virtual RShaderHandle create_shader(const RShaderBlob&, const RShaderLayout&) = 0; // explicit only; mismatch => null
  virtual RPipelineHandle create_pipeline(const RPipelineDesc&) = 0;                 // immutable; cache in core
  virtual RGroupHandle create_group(uint8_t group, const RGroupResource* res,
    size_t n) = 0; // 1:1 material, called directly per draw; no Slab type
  virtual RErr upload_buffer(RBufferHandle dst, size_t off, const void*,
    size_t) = 0; // staging inside; absorbs 4B/256B pad
  virtual RErr upload_texture(RTextureHandle dst, uint8_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
    const void*) = 0;                                      // per-level; row-pitch + sRGB handled inside; mips offline
  virtual RErr destroy(RResourceHandle) = 0;               // deferred to frame end
  virtual class Cmd* acquire_cmd() = 0;                    // command buffer; nullptr on device-lost
  virtual bool acquire_swapchain(RTextureHandle* out) = 0; // false => resize/hidden/0-size; skip frame, no error
  virtual RErr submit(Cmd*) = 0;
  virtual RErr cancel(Cmd*) = 0;
  virtual RErr present() = 0; // browser presents on return; no fence-wait while materialized
  virtual int get_index(RResourceHandle) {
    return -1;
  } // bindless stub
};

class Cmd {
public:
  virtual ~Cmd() = default;

  virtual void begin_render_pass(const RPassDesc&) = 0; // generic; no fixed shadow/main order
  virtual void bind_pipeline(RPipelineHandle) = 0;      // resets current groups (sokol parity)
  virtual void bind_group(uint8_t group, RGroupHandle) = 0;
  virtual void bind_vertex(RBufferHandle) = 0;
  virtual void bind_index(RBufferHandle) = 0;
  virtual void push_vertex_uniform(uint8_t slot, const void*,
    size_t) = 0; // <=128B total; Vulkan=push-const/UBO, WebGPU=uniform page
  virtual void push_fragment_uniform(uint8_t slot, const void*, size_t) = 0; // slot 0..3 SDL parity, uses slot 0
  virtual void draw_indexed(uint32_t base, uint32_t count, uint32_t inst = 1) = 0;
  virtual void end_pass() = 0;
};
