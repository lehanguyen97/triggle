# RHI goals + design choices

## Goal

One `core/` game (chess board viewer, ~100 draws) running on two backends:
Vulkan (full power, Linux) and WebGPU (dev machine / browser).
No rendergraph, no editor, no bindless in v1. Bindless stays a reserved slot.

Non-goals: N-backend abstraction, shader runtime compile, asset baking pipeline,
multithreading, GPU-driven culling. Those are M4+ exercises, not v1.
Also non-goals (from SDL WebGPU lessons): runtime WGSL parsing/reflection,
arbitrary group/binding layouts, global descriptor-array emulation, retained
public texture views, compatible-format reinterpretation, fragment writable
storage, texture atomics. Unsupported combos fail clearly, never silently
downgrade.

## Methods: sokol vs SDL GPU vs Bevy/wgpu vs ours

Narrow tables on purpose — one per step, derivation as text below. No HTML.

### Init

| API | Call |
|---|---|
| sokol | `sg_setup(desc)` |
| SDL3 GPU | `CreateGPUDevice()` + `ClaimWindowForGPUDevice()` |
| Bevy | `RenderDevice::new(wgpu::Device)` |
| Ours | `Device::init(window)` |

Derivation: SDL shape (device + claim). No `sg_setup` globals.

### Buffer

| API | Call |
|---|---|
| sokol | `sg_make_buffer(desc)` -> `sg_buffer{id}` |
| SDL3 GPU | `CreateGPUBuffer()` + `CreateGPUTransferBuffer()` staging |
| Bevy | `create_buffer(BufferDescriptor)` |
| Ours | `create_buffer(RBufferDesc)` |

Derivation: sokol handle (u32) + SDL split (gpu-only + staging). Bevy merged staging is hidden.

### Texture

| API | Call |
|---|---|
| sokol | `sg_make_image(desc)` |
| SDL3 GPU | `CreateGPUTexture()` |
| Bevy | `create_texture(TextureDescriptor)` |
| Ours | `create_texture(RTextureDesc)` |

Derivation: same. Ours adds `TARGET/DEPTH` usage bit like SDL.

### Sampler

| API | Call |
|---|---|
| sokol | `sg_make_sampler(desc)` |
| SDL3 GPU | `CreateGPUSampler()` |
| Bevy | `create_sampler()` |
| Ours | `create_sampler(RSamplerDesc{min,mag,mip,wrap_u/wrap_v,aniso,compare})` |

Derivation: identical, extended for PBR (repeat/mips/aniso). Shadow keeps `Depth+Comparison+Clamp+Nearest`.

### Shader

| API | Call |
|---|---|
| sokol | `sg_make_shader(desc)` (per-backend blobs) |
| SDL3 GPU | `CreateGPUShader(spv/dxil/metal)` offline bytes |
| Bevy | `create_shader_module(ShaderModuleDescriptor)` |
| Ours | `create_shader(blob,layout)` explicit only + sidecar |

Derivation: SDL/Bevy shape, offline bytes in. Sokol per-backend runtime compile rejected. Slang emits both blobs + `*_layout.h`: https://github.com/shader-slang/slang/blob/master/docs/user-guide/08-compiling.md — v1.1 drops the layout-less overload; mismatch is `BadHandle`.

### Pipeline

| API | Call |
|---|---|
| sokol | `sg_make_pipeline(desc)` |
| SDL3 GPU | `CreateGPUGraphicsPipeline()` / `CreateGPUComputePipeline()` |
| Bevy | `PipelineCache::queue_render_pipeline()` |
| Ours | `create_pipeline(RPipelineDesc{attrs[8],double_sided})` |

Derivation: SDL split (graphics vs compute). No Bevy async cache in v1 — blocking create + manual cache map. v1.1 adds `PNUV` second layout + `double_sided` for glTF; still one premul-alpha `blend` preset.

### Bind layout

| API | Call |
|---|---|
| sokol | implicit in `sg_shader_desc` |
| SDL3 GPU | implicit in shader + `BindGPU*` slots |
| Bevy | `AsBindGroup::bind_group_layout_entries()` derive |
| Ours | `RShaderLayout{groups[2]}` typed facts |

Derivation: Bevy derive is the model, handwritten in C++: https://docs.rs/bevy/latest/bevy/render/render_resource/trait.AsBindGroup.html — Frieda lesson: no runtime reflection, layouts from offline sidecar.

### Acquire

| API | Call |
|---|---|
| sokol | `sg_begin_pass({swapchain})` |
| SDL3 GPU | `AcquireGPUCommandBuffer()` + `AcquireGPUSwapchainTexture()` |
| Bevy | `RenderContext::begin_tracked_pass()` |
| Ours | `acquire_cmd()->cmd + acquire_swapchain(&tex)->bool` |

Derivation: SDL two-step (cmd + swaptex separate). sokol hides it in `begin_pass` — rejected, hides resize failure. `false` = resize/hidden/0-size → `resize()` + skip, no error.

### Pass

| API | Call |
|---|---|
| sokol | `sg_begin_pass(action)` / `sg_end_pass()` |
| SDL3 GPU | `BeginGPURenderPass(color,depth)` / `BeginGPUComputePass` / `BeginGPUCopyPass` |
| Bevy | `begin_tracked_pass()` per `RenderGraph` node |
| Ours | `begin_render_pass({color,depth,load/store/clear})` generic / `end_pass()` |

Derivation: SDL 3-pass split wins, copy pass isolates uploads. sokol single pass can't express it. v1.1 drops the fixed `shadow/main` enum — any order, 1 color + 1 depth cap.

### Bind geometry

| API | Call |
|---|---|
| sokol | `sg_apply_bindings{vertex_buffers,index_buffer,...}` |
| SDL3 GPU | `BindGPUVertexBuffers()` + `BindGPUIndexBuffer()` |
| Bevy | `set_vertex_buffer()` + `set_bind_group()` |
| Ours | `bind_vertex(buf)` + `bind_index(buf)` |

Derivation: SDL split (vertex vs index separate). sokol bundles views+samplers — that *is* the bind-group idea, we just name it.

### Bind material

| API | Call |
|---|---|
| sokol | same `sg_apply_bindings` slot |
| SDL3 GPU | `BindGPUFragmentSamplers(slot)` + `BindGPUFragmentStorage*` |
| Bevy | `set_bind_group(1, group)` |
| Ours | `bind_group(0,global)` + `bind_group(1,material)` |

Derivation: Bevy/SDL numbering (group 0/1). sokol `views/smplers` maps to group 1 slots. vkguide ch-4 `MaterialInstance{pipe,set}`: https://vkguide.dev/docs/new_vkguide/chapter_4

### Per-object

| API | Call |
|---|---|
| sokol | `sg_apply_uniforms(ub_slot, range)` |
| SDL3 GPU | `PushGPUVertexUniformData()` |
| Bevy | push via uniform buffer / `SetBindGroup` slot 2 |
| Ours | `push_vertex_uniform(slot,data)` + `push_fragment_uniform(slot,data)` |

Derivation: SDL `Push*` is the portable primitive (Vulkan push-constant/BDA, WebGPU uniforms). sokol `apply_uniforms` identical. Slots 0..3 SDL parity, v1.1 uses slot 0.

### Draw

| API | Call |
|---|---|
| sokol | `sg_draw(base,n,instances)` |
| SDL3 GPU | `DrawGPUPrimitives/IndexedPrimitives()` |
| Bevy | `draw_indexed()` |
| Ours | `draw_indexed(base,count,instances)` |

Derivation: same. Indirect (`DrawGPU*Indirect`) deferred to M4.

### Upload

| API | Call |
|---|---|
| sokol | `sg_update_buffer` / `sg_append_buffer` |
| SDL3 GPU | `BeginGPUCopyPass` + `UploadToGPUBuffer/Texture` |
| Bevy | `queue.write_buffer()` |
| Ours | `upload_buffer()` + `upload_texture(level,rect)` with hidden staging |

Derivation: SDL copy-pass is honest (barrier we need on Vulkan). Ours absorbs WebGPU `4B/256B` pad + row-pitch + async map inside. Mips offline in v1.1; explicit `transfer_buffer+cycle` is the M2 stretch door.

### Submit

| API | Call |
|---|---|
| sokol | `sg_commit()` |
| SDL3 GPU | `SubmitGPUCommandBuffer()` |
| Bevy | `queue.submit()` |
| Ours | `submit(cmd)` + `present()` |

Derivation: SDL split (submit vs present) so WebGPU canvas present differs. Browser presents on return; no fence-wait while materialized (Asyncify).

### Free

| API | Call |
|---|---|
| sokol | `sg_destroy_*` immediate |
| SDL3 GPU | `ReleaseGPU*` |
| Bevy | wgpu drop (refcount) + `TextureCache` |
| Ours | `destroy(handle)` deferred to frame end |

Derivation: sokol-style deletion queue (https://vkguide.dev/docs/new_vkguide/chapter_2), not wgpu refcount — deterministic on Vulkan. Refs retained until queue-done; loss fail-closed.

What we deliberately drop from each: sokol globals + runtime shader compile;
SDL's 6 `BindGPU*` variants collapsed to 2 groups; Bevy's ECS schedules +
`RenderGraph` + async `PipelineCache` (hardcoded 2-pass order instead, vkguide ch-1:
https://vkguide.dev/docs/new_vkguide/chapter_1).

### Example: same triangle, SDL_GPU vs ours

Tradeoff in one screen. SDL exposes transfer buffers, cycling, and 6 bind
entry points because it must run on Vulkan + Metal + D3D12. We hide staging
and fix 2 groups because we only promise Vulkan + WebGPU for ~100 draws.

```c
// SDL_GPU (C) — explicit staging + copy pass + per-stage binds
SDL_GPUTransferBuffer* stage = SDL_CreateGPUTransferBuffer(dev, ...);
void* p = SDL_MapGPUTransferBuffer(dev, stage, false);
memcpy(p, verts, n); SDL_UnmapGPUTransferBuffer(dev, stage);
SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev);
SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){stage,0}, &(SDL_GPUBufferRegion){vb,0,n}, false);
SDL_EndGPUCopyPass(cp);
// ... BeginGPURenderPass, BindGPUGraphicsPipeline,
// BindGPUVertexBuffers, BindGPUFragmentSamplers, PushGPUVertexUniformData,
// DrawGPUIndexedPrimitives, EndGPURenderPass, SubmitGPUCommandBuffer
```

```cpp
// Ours (C++) — staging + barriers + 4B/256B pad hidden inside
RHandle vb = dev->create_buffer({n, RUse::Vertex, false});
dev->upload_buffer(vb, 0, verts, n); // hidden copy; texture path is upload_texture(level,rect) with 256B pitch inside, no cycle flag in v1.1
Cmd* cmd = dev->acquire_cmd();
RHandle swap; if (!dev->acquire_swapchain(&swap)) return; // false -> resize(), skip frame
cmd->begin_render_pass({swap, depth, RLoad::Clear, RLoad::Clear, RStore::Store, RStore::Discard, {0,0,0,1}, 1.0f});
cmd->bind_pipeline(pl);
cmd->bind_group(0, global); cmd->bind_group(1, mat);
cmd->bind_vertex(vb); cmd->bind_index(ib);
cmd->push_vertex_uniform(0, &mvp, sizeof(mvp));
cmd->draw_indexed(0, 3, 1);
cmd->end_pass();
dev->submit(cmd); dev->present();
```

What we lose: Metal/D3D12 portability, fine-grained cycling (`cycle=true`),
explicit copy/compute passes, shared SDL validation + RenderDoc workflows.
What we gain: one upload path, 2 groups, generic `begin_render_pass` (shadow depth-only
then main color+depth) — enough to learn on, and `binding7` stays free for M4 bindless.

### Shading-model agnostic (no RHI change for new looks)

RHI is mechanism, material is policy. Phong / PBR / Toon are different
`.slang` + `RShaderLayout` + `RHandle pipeline`, same verbs. Toon outline, for
example, reuses v1.1 exactly: same `PNUV attrs[8]`, same `group0/1`, same
`push slot 0`, extra `pl_outline` with `cull=front`. Only new GPU *capabilities*
touch `rhi.h`, additively: `fill_mode` (wireframe), `RGBA16F` (HDR), `dim=cube`
(IBL), `begin_compute_pass` (culling/bloom), `binding7` table (bindless). Old
pipelines keep working; unsupported combos fail `BadState`, never downgrade.

## Bindless: same interface, wider arrays (v1 stub)

- Today: `bind_group(1)` = 1 material. Later: `bind_group(1)` = slab of N materials +
  `slot = mesh[instance].slot`. Shader goes from `tex` to
  `table[slot].tex`. CPU goes from re-bind per draw to bind-once per slab.
  `binding7` in each group stays undeclared in v1 so M4 is additive.
  Vulkan `descriptorIndexing+bufferDeviceAddress` stay OFF in v1, enabled behind M4 flag.
  Cache stays command-local; no global cache until churn proves it (both SDL WebGPU
  forks deferred it for the same lifetime/eviction/device-loss reasons).
- Why SDL defers it: WebGPU has no stable bindless yet
  (`sized-binding-arrays` stepping stone, `bindless` resource tables still open),
  Metal Tier1 vs Tier2 and D3D12 tiers force app branching, which breaks SDL's
  "no branching" promise. We only promise Vulkan+WebGPU, so we can reserve the slot.
- Refs: Vulkan extension + sample: https://docs.vulkan.org/samples/latest/samples/extensions/descriptor_indexing/README.html ;
  Bevy slab demo: https://github.com/bevyengine/bevy/blob/main/examples/shader/shader_material_bindless.rs ;
  production: https://wickedengine.net/2021/04/06/bindless-descriptors/ ,
  https://simoncoenen.com/blog/programming/graphics/DoomEternalStudy ;
  WebGPU direction: https://github.com/gpuweb/gpuweb/blob/main/proposals/bindless.md ,
  https://github.com/gpuweb/gpuweb/blob/main/proposals/sized-binding-arrays.md

## Learn order (mirrors `docs/implementation-plan.md`)

- M0 hex grid: https://www.redblobgames.com/grids/hexagons/
- M1 init/loop/deletion/dynamic rendering: https://vkguide.dev/docs/new_vkguide/chapter_1 ,
  https://vkguide.dev/docs/new_vkguide/chapter_2
- M2 meshes/pipelines/descriptors/materials: https://vkguide.dev/docs/new_vkguide/chapter_3 ,
  https://vkguide.dev/docs/new_vkguide/chapter_4
- M3 scene/camera/glTF: https://vkguide.dev/docs/new_vkguide/chapter_5 ,
  https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html

