# RHI goals + design choices

## Goal

One `core/` game (chess board viewer, ~100 draws) running on two backends:
Vulkan (full power, Linux) and WebGPU (dev machine / browser).
No rendergraph, no editor, no bindless in v1. Bindless stays a reserved slot.

Non-goals: N-backend abstraction, shader runtime compile, asset baking pipeline,
multithreading, GPU-driven culling. Those are M4+ exercises, not v1.

## Choices (and why)

1. **WebGPU-shaped verbs, Vulkan-powered.** `beginPass/load/store/clear`,
   `bindPipeline/bindGroup/draw/submit/present`. Barriers and layout transitions
   live inside `rhi/vulkan` only. WebGPU backend is ~1:1. Rationale: least common
   denominator ports; Vulkan superset never leaks into `core/`.
   - https://www.w3.org/TR/webgpu/
   - https://www.w3.org/TR/WGSL/
2. **Handles, not pointers.** `RBuffer/RTexture/RBindGroup = uint32` (0=null) +
   generation counter. Deferred free at frame end. Rationale: backend swap without
   `core/` recompile, stale-handle rejection. Mirrors sokol handles:
   - https://github.com/floooh/sokol/blob/master/sokol_gfx.h
   - SDL3 GPU opaque types: https://wiki.libsdl.org/SDL3/CategoryGPU
3. **Two bind groups: GLOBAL(0) + MATERIAL(1).** Global holds viewProj/lightVP/shadowMap
   (bound once); material holds params+textures (rebound per draw). Per-object data via
   `push()` (Vulkan may lower to BDA/push-constant internally). Rationale: maps 1:1 to
   WebGPU bind groups and vkguide ch-4 `MaterialInstance`; avoids bindless tier issues.
   - https://vkguide.dev/docs/new_vkguide/chapter_4
   - Bevy equivalent (`AsBindGroup`): https://docs.rs/bevy/latest/bevy/render/render_resource/trait.AsBindGroup.html
4. **Two passes, hardcoded order.** Shadow (depth-only) + main (color+depth). No graph
   scheduler until ≥3 dependent passes or transient aliasing is needed. Extension point:
   `vector<Pass{reads,writes,record}>` + `compile()` (topo-sort/cull/alias) — backends unchanged.
   - https://vkguide.dev/docs/new_vkguide/chapter_1
   - https://vkguide.dev/docs/new_vkguide/chapter_2
5. **Offline Slang.** `shaders/*.slang -> *.spv + *.wgsl` via `slangc` at build time.
   No `libslang` in prod, deterministic pipelines, one source for both backends.
   - Offline Slang compile (`slangc`, targets, API): https://github.com/shader-slang/slang/blob/master/docs/user-guide/08-compiling.md
6. **Upload = staging + copy.** Meshes/textures via transfer buffer + copy pass;
   uniforms via per-frame bulk copy. Mirrors SDL `CopyPass/UploadToGPUBuffer` and
   sokol `sg_update_buffer`. Rationale: identical pattern both backends.
7. **Bindless reserved at `binding(0)`.** Index table `array<{mat,tex,smp}>` + global
   `binding_array`s. `GetDescriptorIndex()` stub returns -1 in v1. Vulkan enables
   `descriptorIndexing`; WebGPU stays bound (proposals, not baseline).
   - WebGPU bindless proposal (draft): https://github.com/gpuweb/gpuweb/blob/main/proposals/bindless.md
   - WebGPU sized binding arrays (bindless stepping stone): https://github.com/gpuweb/gpuweb/blob/main/proposals/sized-binding-arrays.md
   - https://docs.vulkan.org/samples/latest/samples/extensions/descriptor_indexing/README.html
   - Bindless in production: https://wickedengine.net/2021/04/06/bindless-descriptors/
   - https://simoncoenen.com/blog/programming/graphics/DoomEternalStudy (DOOM Eternal graphics study — bindless + dynamic draw merging)
   - Bevy demo: https://github.com/bevyengine/bevy/blob/main/examples/shader/shader_material_bindless.rs

## Learn order (mirrors `docs/implementation-plan.md`)

- M0 hex grid: https://www.redblobgames.com/grids/hexagons/
- M1 init/loop/deletion/dynamic rendering: https://vkguide.dev/docs/new_vkguide/chapter_1 ,
  https://vkguide.dev/docs/new_vkguide/chapter_2
- M2 meshes/pipelines/descriptors/materials: https://vkguide.dev/docs/new_vkguide/chapter_3 ,
  https://vkguide.dev/docs/new_vkguide/chapter_4
- M3 scene/camera/glTF: https://vkguide.dev/docs/new_vkguide/chapter_5 ,
  https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html

> Links verified 2026-11-24 via DeepSeek V4.1 Flash (3 subagents fetching each URL).
> Fixes applied: vkguide trailing-slash 404s removed; gpuweb Pages -> github blob;
> slang `a1-compiling.md` -> `08-compiling.md`; wicked canonical URL.
