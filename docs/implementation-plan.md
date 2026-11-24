# Implementation plan — learn while building (C++, SDL3)

Read in order, build in order. Each step is runnable. No Go.

## M0 — skeleton (day 1)

- `src/{core/{board,game,camera},rhi/rhi.h,platform/sdl_main.cpp}`, `CMakeLists (SDL3 FetchContent)`.
- Port `Board` (`NewBoard/computeLines/computeTriangles/FindLine/CanPlace/PlaceBand/checkTriangles`)
  as pure C++ with unit test (91 pegs, lines>0, place+claim on known triangle).
- Learn: axial coords, `max(|q|,|r|,|s|)` constraint.

## M1 — RHI stub + triangle (vkguide ch-1/2, no graph)

- `rhi::Device::createBuffer/Texture/Pipeline/BindGroup/acquire/submit/present`
  backed first by **one** backend (Vulkan on Linux, WebGPU/Dawn elsewhere).
- One `beginPass(CLEAR)->draw->endPass` with hardcoded MVP. Offline Slang quad shader
  (`shaders/quad.slang -> quad.spv + quad.wgsl` via `slangc` custom command).
- Learn: swapchain, `Fence/Semaphore`, `DeletionQueue`, dynamic rendering.

## M2 — chess scene (vkguide ch-3/4-lite)

- Static meshes (board fan, peg sphere, band quads from `rubber-band-plan.md:217`),
  `PipelineBuilder`, depth + resize, `GLOBAL(0)+MATERIAL(1)` groups, Phong.
- `core::DrawContext = vector<RenderObject{indexCount,firstIndex,material,transform}>`,
  `draw_geometry` sorted by material. Orbit camera + `RaySphere` pick + click-click place.
- Learn: VMA staging, `DescriptorAllocatorGrowable` 1:1, `MaterialInstance{pipe,set,pass}`.

## M3 — parity + polish

- Drag + preview mesh, scores/border colors, shadow pass (depth target, `CullFront`,
  board excluded), cylinder pegs, glTF prop via `gltf-rendering-api.md:Phase-1`
  (`image_create_rgba8` + `material{baseColor,tex}` + UVs).
- Learn: shadow `lightVP` ortho, sampler-compare, alpha/mask vs blend.

## M4 — bindless door (only if draws hurt)

- Reserve `binding(0)` index table, add `GetIndex` stub, `#ifdef BINDLESS` Slang branch.
  Pack `MaterialID`s into slabs (cf. `bevy/.../material_bind_groups.rs:94-161`).
  Chess (~100 draws) will not need this — implement only as exercise.

Each milestone: `cmake -B build && cmake --build build`, validation layers on,
`./build/triggle` from repo root (`assets/` CWD). Tag `m0..m4`.
