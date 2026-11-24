# triggle — C++-first 3D Triggle

3D chain-triangle board game. C++ game logic + C++ RHI (Vulkan + WebGPU backends).

- Game spec: `docs/game-spec.md`
- RHI: `docs/rhi-design.md` — SDL-shaped C++ (graphics+copy, 2 groups, explicit layout), Vulkan + WebGPU backends, PBR-ready, bindless-ready
- Build order: `docs/implementation-plan.md` — learn-while-you-build milestones

```
triggle/
  docs/  game-spec.md, rhi-design.md, implementation-plan.md
  src/
    core/      Board, Game, camera, picking — no GPU includes
    rhi/       RHI interface + vulkan/ + webgpu/ backends
    platform/  SDL3 window + main loop (native + emscripten)
  shaders/     Slang sources -> .spv + .wgsl (offline slangc)
  assets/      board/piece meshes (glTF) — local to this repo
```

## Rule

`core/` never includes `vulkan.h` / `webgpu.h`. RHI is a servant: `create/bind/draw/submit`.
