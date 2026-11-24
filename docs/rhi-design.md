# RHI design (normative v1)

`core/` includes only `rhi/rhi.h`. Backends `rhi/vulkan/*`, `rhi/webgpu/*`
implement it. Wire format version `RHI_CMD_VERSION = 1`.

## 1. Types

```cpp
// src/rhi/rhi.h
using RHandle = uint32_t;               // 0 = null; upper 16 bits = generation
enum class RUse : uint8_t { Vertex=1, Index=2, Uniform=4, Storage=8 };
enum class RFmt : uint8_t { RGBA8_SRGB, RGBA8_UNORM, D32F, BC7_SRGB /* deferred */ };
enum class RLoad : uint8_t { Clear, Load, DontCare };
enum class RStore : uint8_t { Store, Discard };
enum class RPass : uint8_t { Shadow, Main };   // fixed order Shadow->Main in v1
enum class RErr : int32_t { Ok=0, BadHandle=-1, BadState=-2, OOM=-3, DeviceLost=-4 };

struct RBufferDesc { size_t size; RUse use; bool hostVisible; };
struct RTextureDesc { RFmt fmt; uint32_t w,h,mips; bool sampled, target, depth; };
struct RShaderBlob { const uint8_t* spv; size_t spvSize;   // Vulkan backend
                     const uint8_t* wgsl; size_t wgslSize; // WebGPU backend
                     const char* vsEntry; const char* fsEntry; };  // "main"
struct RVertexAttr { uint8_t slot; uint8_t fmt; };  // fmt: 0=F32,1=F32x2,2=F32x3,3=F32x4
struct RPipelineDesc { RHandle shader; uint32_t stride; RVertexAttr attrs[4]; uint8_t attrCount;
  bool depthTest; bool depthWrite; uint8_t cull; /*0 none 1 front 2 back*/ bool blend; };
struct RGroupLayout { uint8_t bindings; /* bitmask of bound slots in group */ };
struct RPassDesc { RPass id; RHandle color; /*0=swapchain*/ RHandle depth; /*0=none*/
  RLoad loadC, loadD; RStore storeC, storeD; float clearC[4]; float clearD; };
struct RClear { float c[4]; float d; };
```

Vertex layout v1 (Phong, matches game-spec §2): slot0 `F32x3 pos`, slot1 `F32x3 nrm`,
slot2 `F32x4 col`, stride 40. `SHALL` be the only layout until M3 glTF UVs.

Bind groups v1: group 0 = GLOBAL (`viewProj mat4` 64B @0, `lightVP mat4` 64B @64,
`shadowMap texture+sampler` @1); group 1 = MATERIAL (`params vec4[4]` 64B @0,
optional `albedoTex+smp` @1). Group 2 reserved for OBJECT/push. `binding(0)` of
every group reserved for the future bindless index table (`M4`).

## 2. Device interface (all `RErr` returns; `0` handle = failure)

```cpp
class Device {
 public:
  virtual RErr init(void* sdlWindow) = 0;                    // creates instance/device/swapchain
  virtual RErr resize(uint32_t w, uint32_t h) = 0;           // recreates targets; MAY stall
  virtual RHandle createBuffer(const RBufferDesc&) = 0;
  virtual RHandle createTexture(const RTextureDesc&) = 0;
  virtual RHandle createSampler(bool linear, bool compare) = 0;
  virtual RHandle createShader(const RShaderBlob&) = 0;      // offline bytes; no compile
  virtual RHandle createPipeline(const RPipelineDesc&) = 0;  // immutable; cache in core
  virtual RHandle createGroup(uint8_t group, RHandle* res, size_t n) = 0; // 1:1 material today
  virtual RErr upload(RHandle dst, size_t off, const void*, size_t) = 0; // staging inside
  virtual RErr destroy(RHandle) = 0;                        // deferred to frame end
  virtual Cmd* acquire() = 0;                               // nullptr on resize-needed
  virtual RErr submitAndPresent(Cmd*) = 0;
  virtual int getIndex(RHandle) { return -1; }               // bindless stub until M4
};
class Cmd {
 public:
  virtual void beginPass(const RPassDesc&) = 0;
  virtual void bindPipeline(RHandle) = 0;      // resets current groups (sokol parity)
  virtual void bindGroup(uint8_t group, RHandle) = 0;
  virtual void bindVertex(RHandle) = 0;
  virtual void bindIndex(RHandle) = 0;
  virtual void push(const void*, size_t) = 0;  // ≤128B; Vulkan=push-const/UBO, WebGPU=uniform
  virtual void drawIndexed(uint32_t base, uint32_t count, uint32_t inst=1) = 0;
  virtual void endPass() = 0;
};
```

State machine (violations return `BadState` in debug, ignored in release):
`acquire → beginPass → {bindPipeline→bindGroup*→bindVertex/bindIndex→push→drawIndexed}* → endPass → submitAndPresent`.
`bindPipeline SHALL` reset current groups. `drawIndexed SHALL` use last bound
pipeline + groups + buffers. Pass order v1 `SHALL` be `Shadow, Main`.

## 3. Frame extension point (>2 passes)

Replace the hardcoded 2-call sequence with:

```cpp
struct PassNode { RPassDesc desc; RHandle reads[4]; RHandle writes[2]; };
// v1: nodes = {{shadow},{main}} executed in order.
// later: FrameGraph::compile(nodes) -> topo-sort by reads/writes, cull
//   unreferenced, alias transient targets, then execute. Backends unchanged.
```

Promotion rule: add the graph when a 3rd dependent pass lands or transients need
aliasing — not before.

## 4. Backend mapping (normative calls)

| RHI | Vulkan (`rhi/vulkan`) | WebGPU (`rhi/webgpu`, Dawn) |
|---|---|---|
| `init` | `vkCreateInstance/Device`, VMA, swapchain, `DescriptorAllocatorGrowable` | `wgpuInstanceRequestAdapter/Device`, `surfaceConfigure` |
| `createBuffer` | VMA `vkCreateBuffer` + immediate staging copy | `deviceCreateBuffer` + `queueWriteBuffer` |
| `beginPass(shadow)` | `vkCmdBeginRendering` depth-only, `CLEAR 1.0` | `encoderBeginRenderPass` depth-only |
| `beginPass(main)` | `vkCmdBeginRendering` color+depth, dynamic viewport/scissor | swapchain `getCurrentTextureView` + color+depth |
| `bindGroup(0/1)` | `vkCmdBindDescriptorSets` sets 0/1 | `passEncoderSetBindGroup(0/1)` |
| `push` | push-constant (or UBO fallback) | uniform buffer write |
| `drawIndexed` | `vkCmdDrawIndexed` | `passEncoderDrawIndexed` |
| `submitAndPresent` | `vkQueueSubmit2` + `vkQueuePresentKHR` | `queueSubmit` + canvas present |
| barriers | explicit `vkCmdPipelineBarrier2` inside begin/end | none (implicit) |

Vulkan `SHALL` enable `descriptorIndexing` + `bufferDeviceAddress` at device
creation (bindless-ready) but `SHALL NOT` use them in v1 paths.

## 5. Errors + validation

- Handles carry generation; stale use returns `BadHandle`. `destroy` defers to
  frame end (deletion queue). Debug builds run Vulkan validation
  (`VK_LAYER_KHRONOS_validation` + sync validation) and `Dawn` wire errors to stderr.
- `acquire` returning `nullptr` means resize/out-of-date: caller `SHALL` call
  `resize()` and skip the frame. Present `SHALL` tolerate `suboptimal`.
