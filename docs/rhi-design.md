# RHI design (Vulkan + WebGPU, bindless-ready)

Follows `sokol/sg_bindings + SDL_GPU passes + Bevy AsBindGroup` discussions.
`core/` speaks WebGPU-shaped verbs; `rhi/vulkan|webgpu` translate.
Reference impls on disk: `../sokol/sokol_gfx.h`, `../SDL/include/SDL3/SDL_gpu.h`,
`../bevy/crates/bevy_render/src/render_resource/bindless.rs`,
`../bevy/crates/bevy_render/src/material_bind_groups.rs`,
`../vulkan-guide/docs/new_chapter_4/{engine_arch,materials,new_drawloop}.md`.

## 1. Handles (never raw Vk/WGPU in core)

```cpp
using RBuffer=uint32_t, RTexture=uint32_t, RBindGroup=uint32_t; // 0 = null
struct RBufferDesc { size_t size; Usage usage; }; // VERTEX|INDEX|UNIFORM|STORAGE
struct RTextureDesc { Format fmt; uint32_t w,h,mips; Usage u; }; // SAMPLED|TARGET|DEPTH
struct RShaderBlob { const void* spv; size_t spvSize; const void* wgsl; size_t wgslSize; };
struct RBindGroupLayout { Slot slots[3]; }; // 0:GLOBAL 1:MATERIAL 2:OBJECT (2 reserved)
```

Vulkan backend owns `DescriptorAllocatorGrowable` (vkguide ch-4), BDA lowering,
barrier insertion. WebGPU backend is ~1:1 passthrough. Both behind same `Device`.

## 2. Passes (only 2 for chess — no rendergraph)

```cpp
struct PassDesc { RTexture color, depth; LoadOp load; StoreOp store; ClearValue clear; };
cmd.beginPass(desc); cmd.bindPipeline(p); cmd.bindGroup(0,global); // once
for (obj : drawList) { cmd.bindGroup(1,obj.material); cmd.push({mvp}); cmd.drawIndexed(obj); }
cmd.endPass(); queue.submit(); queue.present();
```

Maps to: `sg_begin_pass(sg_pass)` / `SDL_BeginGPURenderPass` / `wgpu::RenderPassEncoder`.
Current `triggle` opcodes (`command_buffer.go:TCB1`, `api_impl.cpp:BACKEND_CMD_*`):
`PassBegin/PassBeginDefault/PassEnd/ApplyPipeline/BindMesh/BindImage/ApplyUniforms/Draw/Commit`
→ migrate to `BindGroup/Push` (see §3). Keep one `SubmitCommandBuffer` boundary/frame.

## 3. Binding model (bind today, bindless slot later)

Today (Bevy non-bindless = 1:1):
```
global: viewProj, lightVP, shadowMap          // set 0, bound once
material: params + albedoTex + sampler        // set 1, rebound per draw
shader: uniforms[table[slot].mat] + globalHeap[table[slot].tex]  // later
```

Shader (Slang, offline — no runtime compile):
```slang
// bind path (both backends)
[[vk::binding(0,0)]] ConstantBuffer<Global> g;
// bindless path (vulkan only, #ifdef BINDLESS)
Texture2D bindlessTex[] : register(t0, space1);
```

## 4. Uploads + lifetime

- Mesh/texture upload: staging buffer + copy pass (`UploadMesh` in `gfx.go:185` →
  `rhi.upload(buffer/texture)`). Immediate-submit for init, reuse per-frame `BulkCopy`.
- Lifetime: `DeletionQueue` per frame (vkguide ch-2) + `slot generation` on handles
  (fixes `triggle` known issue: no handle validation). Deferred free at frame end.

## 5. Bindless — reserved, not built

- `binding(0)` = index table `array<MaterialBindings{mat,tex,smp}>` (Bevy `material_bind_groups.rs:121` slab).
- `MaterialID -> BindGroup` 1:1 today; slab packs N later (Bevy `limit(4)` demo,
  prod `Auto=64 Metal / 2048 rest`). `GetDescriptorIndex()` stub returns -1.
- Vulkan enables `descriptorIndexing + BDA`; WebGPU stays on bound path
  (see `gpuweb/proposals/bindless.md`, `sized-binding-arrays.md`).

## 6. Backend mapping (what changes from triggle-go/Sokol)

| triggle-go/Sokol | RHI Vulkan | RHI WebGPU |
|---|---|---|
| `sg_make_buffer/image/sampler` | VMA + `uploadMesh` + immediate | Dawn `createBuffer/Texture` |
| `sg_apply_bindings{views,samplers}` | `vkCmdBindDescriptorSets(0,1)` | `setBindGroup(0,1)` |
| `sg_apply_uniforms` | push-constant or UBO (hidden) | uniform bind group |
| `PASS_BEGIN_DEFAULT` swapchain | `acquire+dynamic rendering` + resize | canvas texture view |
| GLSL strings via `go:embed` | Slang `slangc -> .spv` | Slang `slangc -> .wgsl` |
