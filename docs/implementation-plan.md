# Implementation plan — learn while building (C++, SDL3)

Each milestone is a runnable gate. Do not start M(n+1) until gate M(n) passes.
Common commands: `cmake -B build && cmake --build build`,
`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation ./build/triggle` from repo root.

## M0 — core logic + tests (no GPU)

Build: `src/core/{board.{h,cpp},camera.{h,cpp}}`, `tests/board_test.cpp` (assert framework TBD).
Entry: `docs/game-spec.md §1` read. Exit gate:
- `newBoard(5)`: 91 pegs / 174 lines / 145 tris (TC-01).
- `canPlace` matrix (TC-02), triangle claim + score/turn (TC-03), replay determinism (TC-04).
- `clang-format --dry-run --Werror` clean. Tag `m0`.

## M1 — RHI bring-up: triangle (one backend)

Build: `src/rhi/rhi.h` (exact §1–2 of `rhi-design.md`), one backend
(`rhi/vulkan/` on Linux else `rhi/webgpu/`), `src/platform/sdl_main.cpp`,
`shaders/quad.slang -> quad.spv + quad.wgsl` via `slangc` CMake rule.
Entry: game-spec vertex format fixed. Exit gate:
- Window opens at 800×600, one `beginPass(CLEAR)->draw->endPass` triangle, resize safe
  (`acquire==nullptr → resize → skip frame`), validation clean, no `libslang` linked.
- Learn: swapchain, fences/semaphores, deletion queue, dynamic rendering. Tag `m1`.

## M2 — chess scene (Phong, 2 groups, 2 passes)

Build: board fan + sphere peg + band quad generators (game-spec §2), `PipelineBuilder`,
`GLOBAL(0)+MATERIAL(1)`, `DrawContext vector<RenderObject>` sorted by material,
orbit camera + `pickPeg` + click-click place.
Entry: M1 triangle green. Exit gate:
- 91 pegs + board + bands render with correct depth; per-draw `bindGroup(1)` rebind;
  `camDist∈[4,25]`; TC-05 (band mesh 12v/18i) + TC-06 (scripted placement) pass.
- Learn: VMA staging, 1:1 descriptor allocator, `MaterialInstance`. Tag `m2`.

## M3 — parity + polish (shadow + drag + glTF-prop)

Build: shadow depth target (`CullFront`, board excluded), drag + preview mesh
(`y=0.07`), scores/border colors, cylinder pegs, RGBA upload +
`material{baseColor,tex}` + UV pipeline variant.
Entry: M2 scene green. Exit gate:
- Shadow visibly darkens peg contact; preview shows during drag; invalid click clears
  without mutation; glTF prop draws textured; validation + sync-validation clean. Tag `m3`.

## M4 — bindless door (exercise only)

Build: reserve `binding(0)` index table, `getIndex` real impl, `#ifdef BINDLESS`
Slang branch, slab allocator (1 group per N materials). Entry: M3 green.
Exit gate: same pixels with `BINDLESS=1`; draws/frame and `setBindGroup` calls logged
to prove re-bind reduction. Skip if chess stays ~100 draws — document decision. Tag `m4`.
