# Implementation plan — learn while building (C++, SDL3)

Each milestone is a runnable gate. Do not start M(n+1) until gate M(n) passes.
Common commands: `cmake -B build && cmake --build build`,
`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation ./build/triggle` from repo root.

## M0 — core logic + tests (no GPU)

Build: `src/core/{board.{h,cpp},camera.{h,cpp}}`, `tests/board_test.cpp` (assert framework TBD).
Entry: `docs/game-spec.md §1` read. Exit gate:
- `Board(5)`: 91 pegs / 174 candidate bands / 150 tris (TC-01).
- `can_place` matrix (TC-02), ambiguous-pair candidate enumeration, triangle orientation/center
  queries, triangle claim + score/turn (TC-03), replay determinism (TC-04), and game-over/token/tie
  rules (TC-08).
- `clang-format --dry-run --Werror` clean. Tag `m0`.

## M1 — RHI bring-up: triangle (one backend)

Build: `src/rhi/rhi.h` (exact §1–2 of `rhi-design.md` v2, `namespace rhi`), one backend
(`rhi/vulkan/` native; `rhi/webgpu/` is the Emscripten browser build, same
triangle, `build-web/` — see `README.md`), `src/platform/sdl_main.cpp`
(`create_device_async` + `tick_fn` swap from `tick_boot` to `tick_frame`,
`create_surface(window)`, `device.backend()` selecting `.spv` vs `.wgsl` for
single-field `ShaderDesc`), `shaders/quad.slang -> quad.spv + quad.wgsl` via
`slangc` CMake rules, with `src/platform/quad_layout.h` as the hand-authored ABI
contract.
Entry: game-spec vertex format fixed. Exit gate:
- Window opens at 800×600, `CopyPass::upload_buffer`, `acquire_command_buffer` +
  `cmd->acquire_swapchain(surface)`, one `begin_render_pass(LoadOp::Clear)->draw->end()`
  triangle, `submit(cmd)` presenting the swapchain image (no separate `present`),
  resize safe (`!swap → cancel(cmd) → resize_surface → skip frame`, covers hidden/0-size,
  no error), `device.tick()` housekeeping, validation clean, no `libslang` linked.
  Triggle's game-layer seating convention (`group 0 = global`, `group 1 = material`,
  `vec3` 16B padding checked) built on RHI's general `BindGroupLayout`/`BindGroup`.
- Learn: swapchain, fences/semaphores, deletion queue, dynamic rendering. Tag `m1`.

## M2 — chess scene (PBR-ready, 2 groups, 2 passes)

Build: separate `BoardMeshBuilder` (board fan + claimed-triangle + band quad generators),
shared UV sphere peg mesh with per-peg transforms (game-spec §2, `PNC` 40B +
`PNUV` 32B `VertexBufferLayout`s), `PipelineBuilder`, Triggle's game-layer seating
convention (`group 0 = global`, `group 1 = material`) via `BindGroupLayout`/`BindGroup`,
game-side `Global(~256B: view_proj+light_vp+cam_pos+light_dir/light_color)` +
`Material(64B)` + `SamplerDesc` (repeat/mip/aniso), `CopyPass::upload_buffer` +
`CopyPass::upload_texture` (offline mips), `push_uniform` for per-draw transforms,
`DrawContext vector<RenderObject>` sorted by material,
orbit camera + `PegPicker` input + default `AnalyticPegPicker` + click-click place. A future
Box3D adapter is optional and is not an M2 dependency or gate.
Entry: M1 triangle green. Exit gate:
- 91 pegs + board + bands render with correct depth; per-draw `bind_group(1, mat)` rebind;
  `cam_dist∈[4,25]`; TC-05 (band mesh 12v/18i) + TC-06 (scripted placement) +
  TC-07 (picking backend conformance) pass.
  Direct-lit PBR (base_color sRGB + mr linear) correct; orbit zoom shows no shimmer (mips).
- Learn: VMA staging, 1:1 descriptor allocator, `MaterialInstance`. Stretch (not gate):
  dynamic-offset uniform ring (`BindingType::UniformBufferDynamic`) when per-frame UBO churn proves it. Tag `m2`.

## M3 — parity + polish (shadow + drag + glTF-prop)

Build: shadow depth target (`CullMode::Front`, board excluded,
`TextureSampleType::Depth` + `SamplerBindingType::Comparison` +
`AddressMode::ClampToEdge` sampler),
drag + preview mesh (`y=0.07`, premul-alpha `BlendState`), scores/border colors +
game-over title/console feedback,
cylinder pegs, `CopyPass::upload_texture` for `base_color+metallic_roughness+normal+occlusion` +
`CullMode::None` pipeline variant (game-side handling of glTF `doubleSided`) for glTF prop.
Entry: M2 scene green. Exit gate:
- Shadow visibly darkens peg contact; preview shows during drag; invalid click clears
  without mutation; glTF prop draws textured (PBR, normal-derived tangents); validation + sync-validation clean. Tag `m3`.

## M4 — bindless door (exercise only)

Build: Triggle's game-layer convention reserves `binding 7` for the bindless
index table (RHI adds descriptor-array / resource-table support to
`BindGroupLayout` behind an M4 capability flag enabling Vulkan
`descriptorIndexing+bufferDeviceAddress`), `#ifdef BINDLESS` Slang branch, slab
allocator (1 `BindGroup` per N materials). Entry: M3 green.
Exit gate: same pixels with `BINDLESS=1`; draws/frame and `bind_group` calls logged
to prove re-bind reduction. Skip if chess stays ~100 draws — document decision. Tag `m4`.
