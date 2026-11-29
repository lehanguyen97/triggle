#pragma once

#include <cstddef>
#include <cstdint>

constexpr uint32_t RHI_CMD_VERSION = 2;

using RHandle = uint32_t;                                                      // 0 = null; upper 16 bits = generation
enum class RUse : uint8_t { Vertex = 1, Index = 2, Uniform = 4, Storage = 8 }; // Storage reserved M4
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
  RHandle shader;
  uint32_t stride;
  RVertexAttr attrs[8];
  uint8_t attr_count;
  bool depth_test;
  bool depth_write;
  uint8_t cull;      /*0 none 1 front 2 back*/
  bool blend;        /*one premul preset v1*/
  bool double_sided; /*glTF prop, disables cull when true*/
};

// Typed layout facts (Frieda-style sidecar, no runtime reflection).
// v1.1: ONLY explicit layout. No default; create_shader REQUIRES layout.
enum class RSample : uint8_t { FilterableFloat = 0, UnfilterableFloat, Depth, UInt, SInt };
enum class RSampler : uint8_t { Filtering = 0, NonFiltering, Comparison, None /*samplerless*/ };
struct RSlot {
  uint8_t dim; /*2=2D only in v1.1; Cube/Array deferred*/
  RSample sample;
  RSampler sampler;
};
struct RGroupLayout {
  uint8_t slot_count;
  RSlot slots[4]; /*max 4 sampled slots v1.1*/
};
struct RShaderLayout {
  RGroupLayout groups[2]; /*[0]=vertex/global, [1]=fragment/material*/
};
struct RPassDesc {
  RHandle color; /*0=swapchain*/
  RHandle depth; /*0=none*/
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
  virtual RErr init(void* sdl_window) = 0;         // creates instance/device/swapchain
  virtual RErr resize(uint32_t w, uint32_t h) = 0; // recreates targets; MAY stall
  virtual RHandle create_buffer(const RBufferDesc&) = 0;
  virtual RHandle create_texture(const RTextureDesc&) = 0;
  virtual RHandle create_sampler(const RSamplerDesc&) = 0;
  virtual RHandle create_shader(const RShaderBlob&, const RShaderLayout&) = 0; // explicit only; mismatch => 0
  virtual RHandle create_pipeline(const RPipelineDesc&) = 0;                   // immutable; cache in core
  virtual RHandle create_group(uint8_t group, RHandle* res,
    size_t n) = 0; // v1.1: 1:1 material, called directly per draw; no Slab type until M4
  virtual RErr upload_buffer(RHandle dst, size_t off, const void*, size_t) = 0; // staging inside; absorbs 4B/256B pad
  virtual RErr upload_texture(RHandle dst, uint8_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
    const void*) = 0;                               // per-level; row-pitch + sRGB handled inside; mips offline in v1.1
  virtual RErr destroy(RHandle) = 0;                // deferred to frame end
  virtual class Cmd* acquire_cmd() = 0;             // command buffer; nullptr on device-lost
  virtual bool acquire_swapchain(RHandle* out) = 0; // false => resize/hidden/0-size; skip frame, no error
  virtual RErr submit(Cmd*) = 0;
  virtual RErr present() = 0; // browser presents on return; no fence-wait while materialized
  virtual int get_index(RHandle) {
    return -1;
  } // bindless stub until M4
};
class Cmd {
public:
  virtual void begin_render_pass(const RPassDesc&) = 0; // generic; no fixed shadow/main order
  virtual void bind_pipeline(RHandle) = 0;              // resets current groups (sokol parity)
  virtual void bind_group(uint8_t group, RHandle) = 0;
  virtual void bind_vertex(RHandle) = 0;
  virtual void bind_index(RHandle) = 0;
  virtual void push_vertex_uniform(uint8_t slot, const void*,
    size_t) = 0; // <=128B total; Vulkan=push-const/UBO, WebGPU=uniform page
  virtual void push_fragment_uniform(uint8_t slot, const void*, size_t) = 0; // slot 0..3 SDL parity, v1.1 uses slot 0
  virtual void draw_indexed(uint32_t base, uint32_t count, uint32_t inst = 1) = 0;
  virtual void end_pass() = 0;
};
