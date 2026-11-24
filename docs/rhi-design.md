# RHI design (Vulkan + WebGPU, bindless-ready)

`core/` speaks WebGPU-shaped verbs; `rhi/vulkan|webgpu` translate.
Prior art: sokol_gfx (`sg_bindings`, `sg_begin_pass`), SDL3 GPU
(`BeginGPURenderPass`, `BindGPU*`, `PushGPU*`), Bevy `AsBindGroup` + bindless slabs,
vkguide ch-4 (`DescriptorAllocatorGrowable`, `MaterialInstance`, `DrawContext`).

## 1. Handles (never raw Vk/WGPU in core)

```cpp
using RBuffer=uint32_t, RTexture=uint32_t, RBindGroup=uint32_t; // 0 = null
struct RBufferDesc { size_t size; Usage usage; }; // VERTEX|INDEX|UNIFORM|STORAGE
struct RTextureDesc { Format fmt; uint32_t w,h,mips; Usage u; }; // SAMPLED|TARGET|DEPTH
struct RShaderBlob { const void* spv; size_t spvSize; const void* wgsl; size_t wgslSize; };
struct RBindGroupLayout { Slot slots[3]; }; // 0:GLOBAL 1:MATERIAL 2:OBJECT (2 reserved)
```

Vulkan backend owns a growable descriptor allocator, buffer-device-address lowering,
barrier insertion. WebGPU backend is ~1:1 passthrough. Both behind same `Device`.

## 2. Passes (only 2 for chess — no rendergraph)

```cpp
struct PassDesc { RTexture color, depth; LoadOp load; StoreOp store; ClearValue clear; };
cmd.beginPass(desc); cmd.bindPipeline(p); cmd.bindGroup(0,global); // once
for (obj : drawList) { cmd.bindGroup(1,obj.material); cmd.push({mvp}); cmd.drawIndexed(obj); }
cmd.endPass(); queue.submit(); queue.present();
```

One frame = shadow pass + main pass, recorded into a single command stream and
submitted once per frame (one upload + one submit boundary call).

## 3. Binding model (bind today, bindless slot later)

Today (1 material = 1 bind group):
```
global: viewProj, lightVP, shadowMap          // set 0, bound once
material: params + albedoTex + sampler        // set 1, rebound per draw
later: uniforms[table[slot].mat] + globalHeap[table[slot].tex]
```

Shader (Slang, offline — no runtime compile):
```slang
// bind path (both backends)
[[vk::binding(0,0)]] ConstantBuffer<Global> g;
// bindless path (vulkan only, #ifdef BINDLESS)
Texture2D bindlessTex[] : register(t0, space1);
```

## 4. Uploads + lifetime

- Mesh/texture upload: staging buffer + copy pass. Immediate-submit for init,
  reuse per-frame bulk copy for uniforms.
- Lifetime: per-frame deletion queue + handle generation counter (stale IDs are
  rejected). Deferred free at frame end.

## 5. Bindless — reserved, not built

- `binding(0)` = index table `array<MaterialBindings{mat,tex,smp}>` (slab pattern:
  N materials share one bind group, per-draw slot varies).
- `MaterialID -> BindGroup` 1:1 today; slab packs N later (small demo limits for
  testing, large platform-tuned limits in prod, e.g. tighter on Metal).
  `GetDescriptorIndex()` stub returns -1 until then.
- Vulkan enables `descriptorIndexing + BDA`; WebGPU stays on bound path
  (see WebGPU `bindless` + `sized-binding-arrays` proposals).

## 6. Backend mapping (prior Sokol prototype -> RHI)

| Sokol prototype | RHI Vulkan | RHI WebGPU |
|---|---|---|
| `make_buffer/image/sampler` | VMA + staging + immediate submit | `createBuffer/Texture` |
| `apply_bindings{views,samplers}` | `vkCmdBindDescriptorSets(0,1)` | `setBindGroup(0,1)` |
| `apply_uniforms` | push-constant or UBO (hidden) | uniform bind group |
| default-pass swapchain | acquire + dynamic rendering + resize | canvas texture view |
| embedded GLSL strings | Slang `slangc -> .spv` | Slang `slangc -> .wgsl` |

