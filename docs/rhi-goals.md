# RHI goals + design choices

## Goal

A reusable C++20 rendering hardware interface (`namespace rhi`) targeting two
backends — **Vulkan** (native Linux/desktop) and **WebGPU** (browser via
Emscripten/emdawnwebgpu and native Dawn) — with **zero Asyncify/JSPI**. Triggle
(~100 draws) is its first consumer, not its sole target; RHI stays clean of
game- or glTF-specific policy.

Non-goals: N-backend kitchen sink (Metal/D3D12), runtime shader compilation or
`libslang` linkage, runtime WGSL parsing/reflection, runtime bind-group hash
caches, asset baking pipelines, multithreaded command recording, GPU-driven
culling, global descriptor-array emulation, retained public texture views,
compatible-format reinterpretation, fragment writable storage, texture atomics.
Unsupported combinations fail clearly (`Error::Unsupported` / `Error::BadState`
/ null handle), never silently downgrade.

## Methods: sokol vs SDL GPU vs Bevy/wgpu vs ours

Narrow tables on purpose — one per step, derivation as text below. No HTML.

### Init

| API | Call |
|---|---|
| sokol | `sg_setup(desc)` |
| SDL3 GPU | `SDL_CreateGPUDevice()` + `SDL_ClaimWindowForGPUDevice()` |
| Bevy | `RenderDevice::new(wgpu::Device)` |
| Ours | `rhi::create_device_async(desc, on_ready, on_error)` + `poll_bootstrap()` + `destroy_bootstrap()` |

Derivation: WebGPU adapter/device acquisition is asynchronous and we reject
Asyncify/JSPI. Pulling bootstrap out of `Device` eliminates `Device::init()` and
any readiness state enum (`Idle`/`Pending`/`Ready`/`Failed`) — once a `Device`
exists, it is guaranteed ready. App loops (`SDL_MAIN_USE_CALLBACKS`) swap a
phase function pointer (`tick_boot -> tick_frame`) inside `on_ready`, so the
frame hot path has zero init/readiness checks. Vulkan invokes `on_ready`
synchronously.

### Surface

| API | Call |
|---|---|
| sokol | implicit single window in `sg_setup` |
| SDL3 GPU | `SDL_ClaimWindowForGPUDevice(dev, window)` |
| Bevy | `wgpu::Instance::create_surface()` + `surface.configure()` |
| Ours | `create_surface(SDL_Window*)` + `resize_surface(surface, w, h)` + `surface_format(surface)` + `destroy(surface)` |

Derivation: decoupling `Surface` from `Device` lets a device run headless for
compute, offscreen rendering, and automated tests, and supports resizing or
recreating a surface without re-bootstrapping the device.

### Buffer

| API | Call |
|---|---|
| sokol | `sg_make_buffer(desc)` -> `sg_buffer{id}` |
| SDL3 GPU | `SDL_CreateGPUBuffer()` + `SDL_CreateGPUTransferBuffer()` |
| Bevy | `create_buffer(BufferDescriptor)` |
| Ours | `create_buffer(BufferDesc{size, usage})` -> `Buffer` |

Derivation: generational 32-bit `Handle<BufferTag>` (sokol compactness + safety)
with explicit `BufferUsage` flags (`Vertex`, `Index`, `Uniform`, `Storage`,
`CopySrc`, `CopyDst`, `Indirect`). Staging rings live inside `CopyPass` rather
than forcing callers to manage transfer buffers on day one.

### Texture

| API | Call |
|---|---|
| sokol | `sg_make_image(desc)` |
| SDL3 GPU | `SDL_CreateGPUTexture()` |
| Bevy | `create_texture(TextureDescriptor)` |
| Ours | `create_texture(TextureDesc{format, dimension, w, h, layers, mips, samples, usage})` -> `Texture` |

Derivation: WebGPU/SDL shape with explicit `TextureUsage` bitmask (`Sampled`,
`Storage`, `ColorTarget`, `DepthStencil`, `CopySrc`, `CopyDst`) and
`TextureDimension` (`D2`, `D2Array`, `Cube`, `D3`).

### Sampler

| API | Call |
|---|---|
| sokol | `sg_make_sampler(desc)` |
| SDL3 GPU | `SDL_CreateGPUSampler()` |
| Bevy | `create_sampler(SamplerDescriptor)` |
| Ours | `create_sampler(SamplerDesc{min, mag, mip, address_u/v/w, max_anisotropy, compare_enable, compare_op})` -> `Sampler` |

Derivation: standard filter/mipmap/address/anisotropy/comparison descriptor.
Shadow samplers use `compare_enable = true`, `compare_op = CompareOp::Less`,
`AddressMode::ClampToEdge`.

### Shader

| API | Call |
|---|---|
| sokol | `sg_make_shader(desc)` (per-backend blobs) |
| SDL3 GPU | `SDL_CreateGPUShader()` offline bytes |
| Bevy | `create_shader_module(ShaderModuleDescriptor)` |
| Ours | `create_shader(ShaderDesc{code})` -> `Shader` (select blob via `device.backend()`) |

Derivation: single-field `ShaderDesc{std::span<const std::byte> code}`. Shaders
are compiled offline (e.g. `slangc` emitting `.spv` + `.wgsl`, no `libslang`
linkage, no runtime reflection). Callers query constant `device.backend()` to
supply SPIR-V on Vulkan (validated via `0x07230203` magic header) or UTF-8 WGSL
on WebGPU.

### Bind layout

| API | Call |
|---|---|
| sokol | implicit in `sg_shader_desc` |
| SDL3 GPU | implicit in shader + 6 `SDL_BindGPU*` entry points |
| Bevy | `AsBindGroup::bind_group_layout_entries()` + `BindGroup` |
| Ours | `create_bind_group_layout(BindGroupLayoutDesc)` + `create_bind_group(BindGroupDesc)` |

Derivation: first-class `BindGroupLayout` and `BindGroup` handles up to
`MAX_BIND_GROUPS = 4` with explicit `BindingDesc` (`UniformBuffer`,
`UniformBufferDynamic`, `StorageBuffer`, `StorageBufferReadOnly`,
`SampledTexture`, `Sampler`, `StorageTexture`, stage visibility, texture
dim/sample type, sampler binding type, storage format/access). Zero runtime WGSL
reflection and zero runtime bind-group hash cache. Seating charts (like
Triggle's `group 0 = global, group 1 = material`) are consumer policy, not RHI
hardcoding.

### Pipeline

| API | Call |
|---|---|
| sokol | `sg_make_pipeline(desc)` |
| SDL3 GPU | `SDL_CreateGPUGraphicsPipeline()` / `SDL_CreateGPUComputePipeline()` |
| Bevy | `PipelineCache::queue_render_pipeline()` |
| Ours | `create_graphics_pipeline(GraphicsPipelineDesc)` / `create_compute_pipeline(ComputePipelineDesc)` |

Derivation: SDL/WebGPU split between graphics and compute, with general
`BlendState`, `ColorTargetDesc`, `DepthStencilDesc`, `RasterDesc`, and
`VertexBufferLayout` (no glTF `double_sided` bool or hardcoded premul-alpha
preset). Blocking creation; consumers cache pipelines explicitly.

### Acquire

| API | Call |
|---|---|
| sokol | `sg_begin_pass({swapchain})` |
| SDL3 GPU | `SDL_AcquireGPUCommandBuffer()` + `SDL_WaitAndAcquireGPUSwapchainTexture()` |
| Bevy | `RenderContext` + `Surface::get_current_texture()` |
| Ours | `device.acquire_command_buffer()` + `cmd->acquire_swapchain(surface)` -> `SwapchainImage` |

Derivation: SDL two-step split. Hiding acquire inside `begin_render_pass`
obscures resize/minimize recovery. An empty `SwapchainImage` (`!swap`) signals
resize/hidden/0-size: caller invokes `device.cancel(cmd)`, calls
`device.resize_surface(surface, w, h)` when size is positive, and skips the frame cleanly.

### Pass

| API | Call |
|---|---|
| sokol | `sg_begin_pass(action)` / `sg_end_pass()` |
| SDL3 GPU | `SDL_BeginGPUCopyPass` / `SDL_BeginGPURenderPass` / `SDL_BeginGPUComputePass` |
| Bevy | `begin_tracked_pass()` per `RenderGraph` node |
| Ours | `cmd->begin_copy_pass()` / `cmd->begin_render_pass(RenderPassDesc)` / `cmd->begin_compute_pass()` + `pass->end()` |

Derivation: SDL's 3-pass split matches both Vulkan and WebGPU honestly: copy
passes isolate staging/barriers/readbacks, render passes carry arbitrary color
+ optional depth attachments, and compute passes dispatch without render-pass
overhead.

### Bind geometry

| API | Call |
|---|---|
| sokol | `sg_apply_bindings{vertex_buffers, index_buffer, ...}` |
| SDL3 GPU | `SDL_BindGPUVertexBuffers()` + `SDL_BindGPUIndexBuffer()` |
| Bevy | `set_vertex_buffer()` + `set_index_buffer()` |
| Ours | `pass->bind_vertex_buffer(slot, buf, offset)` + `pass->bind_index_buffer(buf, type, offset)` |

Derivation: separate vertex-slot and index-buffer binds with explicit byte
offsets and `IndexType` (`Uint16`/`Uint32`).

### Bind resources

| API | Call |
|---|---|
| sokol | `sg_apply_bindings` views + samplers |
| SDL3 GPU | `SDL_BindGPUVertexSamplers` / `SDL_BindGPUFragmentSamplers` / `SDL_BindGPU*Storage*` |
| Bevy | `set_bind_group(index, group, offsets)` |
| Ours | `pass->bind_group(set, group, dynamic_offsets)` |

Derivation: WebGPU/Vulkan/Bevy model — one verb for all resource types across
sets `0..3`, with dynamic offsets supported on any user group for
`UniformBufferDynamic` bindings.

### Per-draw

| API | Call |
|---|---|
| sokol | `sg_apply_uniforms(ub_slot, range)` |
| SDL3 GPU | `SDL_PushGPUVertexUniformData()` / `SDL_PushGPUFragmentUniformData()` |
| Bevy | dynamic uniform buffer or `set_bind_group` |
| Ours | `pass->push_uniform(data)` (`<= 128` bytes, on `RenderPass` and `ComputePass`) |

Derivation: one portable fast-path primitive for per-draw/per-dispatch constants
(transforms, material IDs, dispatch params). Vulkan lowers it to
`vkCmdPushConstants`; WebGPU reserves `@group(3) @binding(0)` for an internal
dynamic uniform ring whenever `push_uniform_size > 0` (leaving sets `0..2` for
the user, or all `0..3` when `push_uniform_size == 0`).

### Draw

| API | Call |
|---|---|
| sokol | `sg_draw(base, n, instances)` |
| SDL3 GPU | `SDL_DrawGPUPrimitives()` / `SDL_DrawGPUIndexedPrimitives()` / `SDL_DispatchGPUCompute()` |
| Bevy | `draw()` / `draw_indexed()` / `dispatch_workgroups()` |
| Ours | `pass->draw(vcount, inst)` / `pass->draw_indexed(icount, inst)` + `compute_pass->dispatch(x, y, z)` |

Derivation: direct parity across Vulkan and WebGPU. Indirect draw/dispatch stays
an additive future step (`BufferUsage::Indirect` is already reserved).

### Upload & readback

| API | Call |
|---|---|
| sokol | `sg_update_buffer` / `sg_append_buffer` |
| SDL3 GPU | `SDL_BeginGPUCopyPass` + `SDL_UploadToGPUBuffer/Texture` + `SDL_DownloadFromGPUBuffer` |
| Bevy | `queue.write_buffer()` / `copy_buffer_to_buffer()` + `map_async()` |
| Ours | `CopyPass`: `upload_buffer`, `upload_texture`, `copy_buffer`, `copy_texture_to_buffer`, `readback_buffer -> Readback` + `device.poll_readback(rb, on_data) -> ReadbackStatus` |

Derivation: copy pass makes transfer ordering and Vulkan barriers explicit while
keeping staging rings, WebGPU 4B copy alignment, and WebGPU 256B texture
row-pitch padding encapsulated inside the backend. `readback_buffer` +
`poll_readback` gives non-blocking GPU-to-CPU readback with zero Asyncify/JSPI.

### Submit

| API | Call |
|---|---|
| sokol | `sg_commit()` |
| SDL3 GPU | `SDL_SubmitGPUCommandBuffer()` / `SDL_SubmitGPUCommandBufferAndAcquireFence()` |
| Bevy | `queue.submit()` + `surface_texture.present()` |
| Ours | `device.submit(cmd) -> Fence`, `device.cancel(cmd)`, `device.is_signaled(fence)`, `device.release(fence)`, `device.tick()` |

Derivation: folding swapchain presentation into `submit(cmd)` matches SDL3 GPU
and removes the browser vs native `present()` divergence — Vulkan presents via
`vkQueuePresentKHR` right after `vkQueueSubmit2`, native WebGPU calls
`wgpuSurfacePresent`, and browser WebGPU presents on animation-frame return.
`Device::tick()` handles post-init fence/readback polling, deferred destruction,
and WebGPU event pumping.

### Free

| API | Call |
|---|---|
| sokol | `sg_destroy_*` immediate |
| SDL3 GPU | `SDL_ReleaseGPU*` |
| Bevy | wgpu drop (refcount) + `TextureCache` |
| Ours | `device.destroy(handle)` deferred until referencing fences signal |

Derivation: deterministic deletion queue (vkguide ch-2:
https://vkguide.dev/docs/new_vkguide/chapter_2) keyed to submitted `Fence`s and
retired in `Device::tick()`, avoiding both dangling Vulkan hazards and hidden
refcount churn.

What we deliberately drop from each: sokol globals + implicit single swapchain +
runtime shader compile; SDL's 6 `SDL_BindGPU*` slot variants + explicit
`SDL_GPUTransferBuffer` boilerplate; Bevy's ECS schedules + mandatory
`RenderGraph` + async `PipelineCache`.

### Example: same triangle, SDL_GPU vs ours

Tradeoff in one screen. SDL exposes transfer buffers, cycling, and per-stage
binding calls to cover Vulkan + Metal + D3D12. `namespace rhi` v2 keeps the
honest 3-pass split while unifying bindings into `BindGroup`s, folding staging
into `CopyPass`, and unifying per-draw data into `push_uniform`.

```c
// SDL_GPU (C) — explicit transfer buffer + copy pass + per-stage binds
void draw_triangle_sdl(
    SDL_GPUDevice* dev,
    SDL_Window* window,
    SDL_GPUGraphicsPipeline* pipeline,
    SDL_GPUBuffer* vb,
    SDL_GPUBuffer* ib,
    const void* verts,
    Uint32 verts_size,
    const SDL_GPUTextureSamplerBinding* frag_samplers,
    Uint32 frag_sampler_count,
    const float mvp[16]) {
  SDL_GPUTransferBufferCreateInfo tb_info = {0};
  tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tb_info.size = verts_size;
  SDL_GPUTransferBuffer* stage = SDL_CreateGPUTransferBuffer(dev, &tb_info);
  void* mapped = SDL_MapGPUTransferBuffer(dev, stage, false);
  SDL_memcpy(mapped, verts, verts_size);
  SDL_UnmapGPUTransferBuffer(dev, stage);

  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUTransferBufferLocation src = {stage, 0};
  SDL_GPUBufferRegion dst = {vb, 0, verts_size};
  SDL_UploadToGPUBuffer(cp, &src, &dst, false);
  SDL_EndGPUCopyPass(cp);
  SDL_ReleaseGPUTransferBuffer(dev, stage);

  SDL_GPUTexture* swap = NULL;
  if (!SDL_WaitAndAcquireGPUSwapchainTexture(cb, window, &swap, NULL, NULL) || !swap) {
    SDL_CancelGPUCommandBuffer(cb);
    return;
  }

  SDL_GPUColorTargetInfo color = {0};
  color.texture = swap;
  color.clear_color = (SDL_FColor){0.0f, 0.0f, 0.0f, 1.0f};
  color.load_op = SDL_GPU_LOADOP_CLEAR;
  color.store_op = SDL_GPU_STOREOP_STORE;

  SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cb, &color, 1, NULL);
  SDL_BindGPUGraphicsPipeline(rp, pipeline);
  SDL_GPUBufferBinding vb_bind = {vb, 0};
  SDL_BindGPUVertexBuffers(rp, 0, &vb_bind, 1);
  SDL_GPUBufferBinding ib_bind = {ib, 0};
  SDL_BindGPUIndexBuffer(rp, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_16BIT);
  SDL_BindGPUFragmentSamplers(rp, 0, frag_samplers, frag_sampler_count);
  SDL_PushGPUVertexUniformData(cb, 0, mvp, sizeof(float) * 16);
  SDL_DrawGPUIndexedPrimitives(rp, 3, 1, 0, 0, 0);
  SDL_EndGPURenderPass(rp);
  SDL_SubmitGPUCommandBuffer(cb);
}
```

```cpp
// Ours (C++, namespace rhi v2) — CopyPass staging + general BindGroup + push_uniform + present-in-submit
void draw_triangle_rhi(
    rhi::Device& dev,
    rhi::Surface surface,
    rhi::Texture depth,
    rhi::GraphicsPipeline pipeline,
    rhi::BindGroup global_group,
    rhi::BindGroup material_group,
    rhi::Buffer vb,
    rhi::Buffer ib,
    std::span<const std::byte> verts,
    const float (&mvp)[16]) {
  dev.tick();

  rhi::CommandBuffer* cmd = dev.acquire_command_buffer();
  if (!cmd) {
    return;
  }

  rhi::SwapchainImage swap = cmd->acquire_swapchain(surface);
  if (!swap) {
    dev.cancel(cmd);
    return;
  }

  rhi::CopyPass* copy = cmd->begin_copy_pass();
  copy->upload_buffer(vb, 0, verts);
  copy->end();

  rhi::ColorAttachment color{};
  color.texture = swap.texture;
  color.load_op = rhi::LoadOp::Clear;
  color.store_op = rhi::StoreOp::Store;
  color.clear_color[0] = 0.0f;
  color.clear_color[1] = 0.0f;
  color.clear_color[2] = 0.0f;
  color.clear_color[3] = 1.0f;

  rhi::DepthAttachment depth_att{};
  depth_att.texture = depth;
  depth_att.depth_load_op = rhi::LoadOp::Clear;
  depth_att.depth_store_op = rhi::StoreOp::Discard;
  depth_att.clear_depth = 1.0f;

  rhi::RenderPassDesc pass_desc{};
  pass_desc.color_attachments = std::span<const rhi::ColorAttachment>(&color, 1);
  pass_desc.depth_attachment = depth_att;

  rhi::RenderPass* pass = cmd->begin_render_pass(pass_desc);
  pass->bind_pipeline(pipeline);
  pass->bind_group(0, global_group);
  pass->bind_group(1, material_group);
  pass->bind_vertex_buffer(0, vb);
  pass->bind_index_buffer(ib, rhi::IndexType::Uint16);
  pass->push_uniform(std::as_bytes(std::span<const float, 16>(mvp)));
  pass->draw_indexed(3);
  pass->end();

  rhi::Fence fence = dev.submit(cmd);
  dev.release(fence);
}
```

What we lose: Metal/D3D12 portability, explicit transfer-buffer cycling
(`cycle = true`), and shared SDL validation tooling.
What we gain: a reusable Vulkan + WebGPU RHI with zero Asyncify/JSPI, decoupled
headless-capable `Surface`, full `CopyPass`/`RenderPass`/`ComputePass` split,
general `BindGroupLayout`/`BindGroup` (up to 4 sets), portable `push_uniform`,
async `Readback`, and present-in-submit — clean enough to outlive Triggle.

### Shading-model agnostic (no RHI change for new looks)

RHI is mechanism, material is policy. Unlit, Phong, PBR, and Toon are different
`.slang` shaders + `BindGroupLayout`s + `GraphicsPipeline`s using the exact same
verbs. A toon outline pass, for instance, needs zero RHI changes: bind a second
`GraphicsPipeline` with `RasterDesc{.cull = CullMode::Front}` and a custom
`BlendState`. HDR (`Format::RGBA16F`), cubemap IBL (`TextureDimension::Cube`),
wireframe (`FillMode::Line`), and compute post-processing (`ComputePass`) are
already first-class in v2; unsupported backend combos fail with
`Error::Unsupported` / `Error::BadState`, never silently downgrade.

## Bindless: same interface, wider arrays (M4 door)

- Today: a consumer binds one `BindGroup` per material (or a small slab of UBO
  entries). Later: `BindGroupLayout` adds a descriptor-array / resource-table
  binding entry type, and shaders index `table[slot].tex` using an index passed
  via `push_uniform` or an instance buffer. CPU goes from re-binding per draw to
  binding one table per pass.
- RHI itself does not reserve a hardcoded binding number (such as `binding 7`);
  individual consumers (like Triggle's M4 plan) can reserve their own slot in
  their shader seating chart so M4 is additive without renumbering.
- Vulkan `descriptorIndexing` and `bufferDeviceAddress` stay OFF in base v2 and
  enable behind an explicit M4 capability flag. There is no global bind-group
  hash cache.
- Why SDL defers bindless: WebGPU has no stable bindless yet
  (`sized-binding-arrays` stepping stone, `bindless` resource tables still
  open), and Metal Tier 1/2 plus D3D12 tiers force app branching. Targeting
  Vulkan + WebGPU keeps the extension surface small and explicit.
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
