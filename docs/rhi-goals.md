# RHI goals + design choices

## Goal

One `core/` game (chess board viewer, ~100 draws) running on two backends:
Vulkan (full power, Linux) and WebGPU (dev machine / browser).
No rendergraph, no editor, no bindless in v1. Bindless stays a reserved slot.

Non-goals: N-backend abstraction, shader runtime compile, asset baking pipeline,
multithreading, GPU-driven culling. Those are M4+ exercises, not v1.

## Methods: sokol vs SDL GPU vs Bevy/wgpu vs ours

| Step | sokol (`sokol_gfx.h`) | SDL3 GPU (`SDL_gpu.h`) | Bevy (`RenderDevice`, wgpu) | Ours (`rhi::Device/Cmd`) | Derivation |
|---|---|---|---|---|---|
| Init | `sg_setup(desc)` | `CreateGPUDevice()` + `ClaimWindowForGPUDevice()` | `RenderDevice::new(wgpu::Device)` | `Device::init(window)` | SDL shape (device + claim). No `sg_setup` globals. |
| Buffer | `sg_make_buffer(desc)` -> `sg_buffer{id}` | `CreateGPUBuffer()` -> `SDL_GPUBuffer*` + `CreateGPUTransferBuffer()` staging | `create_buffer(BufferDescriptor)` | `createBuffer(RBufferDesc)` -> `RBuffer` | sokol handle (u32) + SDL split (gpu-only + staging). Bevy/wgpu merged staging is hidden. |
| Texture | `sg_make_image(desc)` | `CreateGPUTexture()` | `create_texture(TextureDescriptor)` | `createTexture(RTextureDesc)` | Same. Ours adds `TARGET/DEPTH` usage bit like SDL. |
| Sampler | `sg_make_sampler(desc)` | `CreateGPUSampler()` | `create_sampler()` | `createSampler()` | Identical. |
| Shader | `sg_make_shader(desc)` (per-backend blobs) | `CreateGPUShader(spv/dxil/metal)` offline bytes | `create_shader_module(ShaderModuleDescriptor)` | `createShader(RShaderBlob{spv,wgsl})` | SDL/Bevy shape: offline bytes in. Sokol compiles per-backend at runtime — rejected. Slang emits both blobs: https://github.com/shader-slang/slang/blob/master/docs/user-guide/08-compiling.md |
| Pipeline | `sg_make_pipeline(desc)` | `CreateGPUGraphicsPipeline() / CreateGPUComputePipeline()` | `PipelineCache::queue_render_pipeline()` | `createPipeline(RPipelineDesc)` | SDL split (graphics vs compute). No Bevy async cache in v1 — blocking create + manual cache map. |
| Bind layout | implicit in `sg_shader_desc` attrs/UBs/views/samplers | implicit in shader + `BindGPU*` slots | `AsBindGroup::bind_group_layout_entries()` derive | `RBindGroupLayout{slots[3]}` explicit | Bevy derive is the model, handwritten in C++: https://docs.rs/bevy/latest/bevy/render/render_resource/trait.AsBindGroup.html |
| Acquire | `sg_begin_pass({swapchain})` | `AcquireGPUCommandBuffer()` + `AcquireGPUSwapchainTexture()` | `RenderContext::begin_tracked_pass()` | `acquire() -> (cmd, swapTex)` | SDL two-step (cmd + swaptex separate). sokol hides it in `begin_pass` — rejected, hides resize failure. |
| Pass | `sg_begin_pass(action)` / `sg_end_pass()` | `BeginGPURenderPass(color,depth)` / `BeginGPUComputePass` / `BeginGPUCopyPass` / `End*` | `begin_tracked_pass()` per `RenderGraph` node | `beginPass(PassDesc{color,depth,load,store,clear})` / `endPass()` | SDL 3-pass split wins: copy pass isolates uploads. sokol single pass can't express it. |
| Bind geometry | `sg_apply_bindings{vertex_buffers,index_buffer,views,samplers}` | `BindGPUVertexBuffers()` + `BindGPUIndexBuffer()` | `set_vertex_buffer()` + `set_bind_group()` | `bindVertex(buf)` + `bindIndex(buf)` | SDL split (vertex vs index separate calls). sokol bundles views+samplers into one struct — that *is* the bind-group idea, we just name it. |
| Bind material | same `sg_apply_bindings` slot | `BindGPUFragmentSamplers(slot)` + `BindGPUFragmentStorage*` | `set_bind_group(1, group)` | `bindGroup(0,global)` + `bindGroup(1,material)` | Bevy/SDL numbering (group 0/1). sokol `views[slot]/samplers[slot]` maps to group 1 slots. vkguide ch-4 `MaterialInstance{pipe,set}` is the same thing: https://vkguide.dev/docs/new_vkguide/chapter_4 |
| Per-object | `sg_apply_uniforms(ub_slot, range)` | `PushGPUVertexUniformData()` | push via uniform buffer / `SetBindGroup` slot 2 | `push({mvp, matId})` | SDL `Push*` is the portable primitive (Vulkan lowers to push-constant/BDA internally, WebGPU lowers to uniforms). sokol `apply_uniforms` identical. |
| Draw | `sg_draw(base,n,instances)` | `DrawGPUPrimitives/IndexedPrimitives()` | `draw_indexed()` | `drawIndexed(base,count,instances)` | Same. Indirect (`DrawGPU*Indirect`) deferred to M4. |
| Upload | `sg_update_buffer` / `sg_append_buffer` | `BeginGPUCopyPass` + `UploadToGPUBuffer/Texture` | `queue.write_buffer()` | `upload(buffer,bytes)` inside copy pass | SDL copy-pass is the honest primitive; sokol `update` hides the barrier we need on Vulkan. |
| Submit | `sg_commit()` | `SubmitGPUCommandBuffer()` / `...AndAcquireFence()` | `queue.submit()` | `submit(cmd)` + `present()` | SDL split (submit vs present separate) so WebGPU canvas present differs. |
| Free | `sg_destroy_*` immediate | `ReleaseGPU*` | wgpu drop (refcount) + `TextureCache` | `destroy(handle)` deferred to frame end | sokol-style deferred free (deletion queue, vkguide ch-2: https://vkguide.dev/docs/new_vkguide/chapter_2), not wgpu refcount — deterministic on Vulkan. |

What we deliberately drop from each: sokol globals + runtime shader compile;
SDL's 6 `BindGPU*` variants collapsed to 2 groups; Bevy's ECS schedules +
`RenderGraph` + async `PipelineCache` (hardcoded 2-pass order instead, vkguide ch-1:
https://vkguide.dev/docs/new_vkguide/chapter_1).

## Bindless: same interface, wider arrays (v1 stub)

- Today: `bindGroup(1)` = 1 material. Later: `bindGroup(1)` = slab of N materials +
  `slot = mesh[instance].slot`. Shader goes from `tex` to
  `globalHeap[table[slot].tex]`. CPU goes from re-bind per draw to bind-once per slab.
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

> Links verified 2026-11-24 via DeepSeek V4.1 Flash (3 subagents fetching each URL).
