# RHI design (normative v1.1)

`core/` includes only `rhi/rhi.h`. Backends `rhi/vulkan/*`, `rhi/webgpu/*`
implement it. Wire format version `RHI_CMD_VERSION = 2`.
RHI is mechanism, not policy: Phong / PBR / Toon are different shaders +
layouts + pipelines, never new RHI verbs for a new look. New verbs only for
new GPU capabilities (wireframe, float target, compute, cube, bindless).

## 1. Types

```cpp
// src/rhi/rhi.h
template <typename Tag> struct RHandle {
  uint32_t raw = 0;
  explicit constexpr operator bool() const { return raw != 0; }
  constexpr bool operator==(const RHandle&) const = default;
};
struct RBufferTag {};
struct RTextureTag {};
struct RSamplerTag {};
struct RShaderTag {};
struct RPipelineTag {};
struct RGroupTag {};
// 0 = null; upper 16 bits = generation, lower 16 bits = index
using RBufferHandle = RHandle<RBufferTag>;
using RTextureHandle = RHandle<RTextureTag>;
using RSamplerHandle = RHandle<RSamplerTag>;
using RShaderHandle = RHandle<RShaderTag>;
using RPipelineHandle = RHandle<RPipelineTag>;
using RGroupHandle = RHandle<RGroupTag>;
struct RGroupResource { /* implicitly constructible from RBufferHandle, RTextureHandle, RSamplerHandle */ uint32_t raw = 0; };
struct RResourceHandle { /* implicitly constructible from any RHandle<Tag> */ uint32_t raw = 0; };

enum class RDeviceState : uint8_t { Idle, Pending, Ready, Failed };
enum class RUse : uint8_t { Vertex=1, Index=2, Uniform=4, Storage=8 }; // Storage reserved M4
enum class RFmt : uint8_t { RGBA8_SRGB, RGBA8_UNORM, D32F, RGBA16F /*HDR deferred*/, BC7_SRGB /*deferred*/ };
enum class RLoad : uint8_t { Clear, Load, DontCare };
enum class RStore : uint8_t { Store, Discard };
enum class RErr : int32_t { Ok=0, BadHandle=-1, BadState=-2, OOM=-3, DeviceLost=-4 };
enum class RFilter : uint8_t { Nearest, Linear };
enum class RMip : uint8_t { None, Nearest, Linear };
enum class RWrap : uint8_t { Clamp, Repeat };
enum class RCompare : uint8_t { None, Less };

struct RBufferDesc { size_t size; RUse use; bool host_visible; };
struct RTextureDesc { RFmt fmt; uint32_t w,h; uint8_t mips; bool sampled, target, depth; };
struct RShaderBlob { const uint8_t* spv; size_t spv_size;   // Vulkan backend
                     const uint8_t* wgsl; size_t wgsl_size; // WebGPU backend
                     const char* vs_entry; const char* fs_entry; };  // "main"
struct RVertexAttr { uint8_t slot; uint8_t fmt; };  // fmt: 0=F32,1=F32x2,2=F32x3,3=F32x4
struct RSamplerDesc { RFilter min, mag; RMip mip; RWrap wrap_u, wrap_v; uint8_t aniso; RCompare compare; };
struct RPipelineDesc { RShaderHandle shader; uint32_t stride; RVertexAttr attrs[8]; uint8_t attr_count;
  bool depth_test; bool depth_write; uint8_t cull; /*0 none 1 front 2 back*/ bool blend; /*one premul preset v1*/
  bool double_sided; /*glTF prop, disables cull when true*/ };
// Typed layout facts (Frieda-style sidecar, no runtime reflection).
// v1.1: ONLY explicit layout. No default; create_shader REQUIRES layout.
enum class RSample : uint8_t { FilterableFloat=0, UnfilterableFloat, Depth, UInt, SInt };
enum class RSampler : uint8_t { Filtering=0, NonFiltering, Comparison, None /*samplerless*/ };
struct RSlot { uint8_t dim; /*2=2D only in v1.1; Cube/Array deferred*/ RSample sample; RSampler sampler; };
struct RGroupLayout { uint8_t slot_count; RSlot slots[4]; /*max 4 sampled slots v1.1*/ };
struct RShaderLayout { RGroupLayout groups[2]; /*[0]=vertex/global, [1]=fragment/material*/ };
struct RPassDesc { RTextureHandle color; /*null=swapchain*/ RTextureHandle depth; /*null=none*/
  RLoad load_c, load_d; RStore store_c, store_d; float clear_c[4]; float clear_d; };
struct RClear { float c[4]; float d; };
```

Vertex layouts v1.1 (both live, immutable per pipeline, cached by game):
`PNC`: slot0 `F32x3 pos`, slot1 `F32x3 nrm`, slot2 `F32x4 col`, stride 40 (board/peg/band).
`PNUV`: slot0 `F32x3 pos`, slot1 `F32x3 nrm`, slot2 `F32x2 uv`, stride 32 (textured board/prop).
Tangents for normal maps are derived in-shader from `dFdx(uv)`; no 4th attribute in v1.1.

Bind groups v1.1 (seating chart — all Slang/WGSL SHALL follow it):
group 0 = GLOBAL (`binding0` = global UBO, game-defined `Global{view_proj+light_vp+cam_pos+light_dir/light_color+ambient}` ~256B;
`binding1` = `shadow_map texture+sampler`);
group 1 = MATERIAL (`binding0` = material UBO, game-defined `Material{base_color+mr_oc_em+emissive+flags}` 64B;
`binding1..4` = up to 4 PBR maps `base_color(sRGB)+metallic_roughness(linear)+normal(linear)+occlusion`).
Group 2 reserved for OBJECT/push. `binding7` of every group reserved for the future bindless table (`M4`);
SHALL be left undeclared in v1.1 shaders so M4 is additive, not a renumber.
`slangc` SHALL emit `.spv` (`vk::binding`) + `.wgsl` (`@group/@binding`).
Simple/stable interfaces use hand-authored layout headers checked by C++ static assertions
plus a compact offline reflection contract; runtime SHALL NOT parse/reflect WGSL.
Source discipline: `vec3` = 16B aligned (explicit padding),
no implicit-derivative sampling after non-uniform `discard` (use explicit LOD),
depth vs comparison sampling are distinct `RSample/RSampler` facts.

## 2. Device interface (all `RErr` returns; null handle = failure)

```cpp
class Device {
 public:
  virtual ~Device() = default;
  virtual RDeviceState state() const = 0;                     // Idle/Pending/Ready/Failed
  virtual void tick() {}                                      // pumps async backend events (WebGPU instance)
  virtual RErr init(void* sdl_window) = 0;                    // creates instance/device/swapchain
  virtual RErr resize(uint32_t w, uint32_t h) = 0;           // recreates targets; MAY stall
  virtual RBufferHandle create_buffer(const RBufferDesc&) = 0;
  virtual RTextureHandle create_texture(const RTextureDesc&) = 0;
  virtual RSamplerHandle create_sampler(const RSamplerDesc&) = 0;
  virtual RShaderHandle create_shader(const RShaderBlob&, const RShaderLayout&) = 0; // explicit only; mismatch => null
  virtual RPipelineHandle create_pipeline(const RPipelineDesc&) = 0;  // immutable; cache in core
  virtual RGroupHandle create_group(uint8_t group, const RGroupResource* res, size_t n) = 0; // v1.1: 1:1 material, called directly per draw; no Slab type until M4
  virtual RErr upload_buffer(RBufferHandle dst, size_t off, const void*, size_t) = 0; // staging inside; absorbs 4B/256B pad
  virtual RErr upload_texture(RTextureHandle dst, uint8_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void*) = 0; // per-level; row-pitch + sRGB handled inside; mips offline in v1.1
  virtual RErr destroy(RResourceHandle) = 0;                 // deferred to frame end
  virtual class Cmd* acquire_cmd() = 0;                      // command buffer; nullptr on device-lost
  virtual bool acquire_swapchain(RTextureHandle* out) = 0;   // false => resize/hidden/0-size; caller calls cancel(cmd), resize(), and skips frame
  virtual RErr submit(Cmd*) = 0;
  virtual RErr cancel(Cmd*) = 0;                             // aborts an acquired Cmd without submitting/presenting
  virtual RErr present() = 0;                                // browser presents on return; no fence-wait while materialized
  virtual int get_index(RResourceHandle) { return -1; }      // bindless stub until M4
};
class Cmd {
 public:
  virtual ~Cmd() = default;
  virtual void begin_render_pass(const RPassDesc&) = 0;      // generic; no fixed shadow/main order
  virtual void bind_pipeline(RPipelineHandle) = 0;           // resets current groups (sokol parity)
  virtual void bind_group(uint8_t group, RGroupHandle) = 0;
  virtual void bind_vertex(RBufferHandle) = 0;
  virtual void bind_index(RBufferHandle) = 0;
  virtual void push_vertex_uniform(uint8_t slot, const void*, size_t) = 0;   // <=128B total; Vulkan=push-const/UBO, WebGPU=uniform page
  virtual void push_fragment_uniform(uint8_t slot, const void*, size_t) = 0; // slot 0..3 SDL parity, v1.1 uses slot 0
  virtual void draw_indexed(uint32_t base, uint32_t count, uint32_t inst=1) = 0;
  virtual void end_pass() = 0;
};
```

State machine (violations return `BadState` in debug, ignored in release):
`acquire_cmd → acquire_swapchain → begin_render_pass → {bind_pipeline→bind_group*→bind_vertex/bind_index→push*→draw_indexed}* → end_pass → submit → present` (or `cancel(cmd)` at any point after `acquire_cmd` before `submit`).
`bind_pipeline SHALL` reset current groups. `draw_indexed SHALL` use last bound
pipeline + groups + buffers. Any number of passes per frame in any order;
v1.1 game uses `shadow depth-only` then `main color+depth`.

## 3. Frame extension point (>2 passes / post)

Replace the 2-call sequence with:

```cpp
struct PassNode { RPassDesc desc; RTextureHandle reads[4]; RTextureHandle writes[2]; };
// v1.1: nodes = {{shadow},{main}} executed in order.
// later: FrameGraph::compile(nodes) -> topo-sort by reads/writes, cull
//   unreferenced, alias transient targets, then execute. Backends unchanged.
```

Promotion rule: add the graph when a 3rd dependent pass (post/vignette) or transient aliasing lands — not before.
Explicit `transfer_buffer + cycle bool` is the same door: `upload_buffer/upload_texture`
become thin wrappers over `map(cycle)+begin_copy_pass+upload+end` when per-frame
UBO churn proves it (M2 stretch).

## 4. Backend mapping (normative calls)

| RHI | Vulkan (`rhi/vulkan`) | WebGPU (`rhi/webgpu`, Dawn) |
|---|---|---|
| `init` | `vkCreateInstance/Device`, VMA, swapchain, `DescriptorAllocatorGrowable` | `wgpuInstanceRequestAdapter/Device`, `surfaceConfigure` |
| `create_buffer` | VMA `vkCreateBuffer` + immediate staging copy | `deviceCreateBuffer` + `queueWriteBuffer` |
| `upload_texture` | staging + `vkCmdCopyBufferToImage` per level, `VK_IMAGE_LAYOUT_TRANSFER_DST` | per-level `queueWriteTexture`, 256B row-pitch padded inside |
| `begin_render_pass(shadow)` | `vkCmdBeginRendering` depth-only, `CLEAR 1.0` | `encoderBeginRenderPass` depth-only |
| `begin_render_pass(main)` | `vkCmdBeginRendering` color+depth, dynamic viewport/scissor | swapchain `getCurrentTextureView` + color+depth |
| `bind_group(0/1)` | `vkCmdBindDescriptorSets` sets 0/1 | `passEncoderSetBindGroup(0/1)` |
| `push_*_uniform` | push-constant (or UBO fallback) | uniform buffer page + dynamic offsets |
| `draw_indexed` | `vkCmdDrawIndexed` | `passEncoderDrawIndexed` |
| `submit/present` | `vkQueueSubmit2` + `vkQueuePresentKHR` | `queueSubmit` + canvas present |
| barriers | explicit `vkCmdPipelineBarrier2` inside begin/end | none (implicit) |

Vulkan `SHALL NOT` enable `descriptorIndexing` + `bufferDeviceAddress` in v1.1
paths; M4 enables them behind a flag. Bind-group cache is command-local only
(no global cache); pipelines own layouts derived from `RShaderLayout`, validated
against pass formats/samples/extent before encode. `push` (≤128B) lowers to
push-constant/UBO on Vulkan and to per-command uniform pages + dynamic offsets
on WebGPU; separate uniform bind-groups so `push` never invalidates resources.
Unsupported format/sample/usage combos fail with `BadState`/`BadHandle`, never
silent downgrade.

## 5. Errors + validation

- Handles carry generation; stale use returns `BadHandle`. `destroy` defers to
  frame end (deletion queue). Debug builds run Vulkan validation
  (`VK_LAYER_KHRONOS_validation` + sync validation) and `Dawn` wire errors to stderr.
- `acquire_swapchain` returning `false` means resize/out-of-date: caller `SHALL` call
  `cancel(cmd)`, `resize()`, and skip the frame. Present `SHALL` tolerate `suboptimal`.
