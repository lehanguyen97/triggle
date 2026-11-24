# triggle-go — C++-first 3D Triggle (spec carried over from `triggle/` Go version)

`triggle/` (Go game + Sokol backend, branch `wasm-go`) is the **spec reference**.
This repo is C++-first: no Go for game logic. Same game, new RHI.

- Game spec: `docs/game-spec.md` (extracted from `triggle/game/board.go`, `game.go`, `ai/*.md`)
- RHI: `docs/rhi-design.md` — WebGPU-shaped, Vulkan + WebGPU backends, bindless-ready
- Build order: `docs/implementation-plan.md` — learn-while-you-build milestones

```
triggle-go/
  docs/  game-spec.md, rhi-design.md, implementation-plan.md
  src/
    core/      Board, Game, camera, picking — no GPU includes
    rhi/       RHI interface + vulkan/ + webgpu/ backends
    platform/  SDL3 window + main loop (native + emscripten)
  shaders/     Slang sources -> .spv + .wgsl (offline slangc)
  assets/      board/piece meshes (glTF), symlink or copy from ../triggle-go/assets
```

## Rule

`core/` never includes `vulkan.h` / `webgpu.h`. RHI is a servant: `create/bind/draw/submit`.
