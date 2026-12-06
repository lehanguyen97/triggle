# triggle — C++-first 3D Triggle

3D chain-triangle board game. C++ game logic + C++ RHI (Vulkan + WebGPU backends).

- Game spec: `docs/game-spec.md`
- RHI: `docs/rhi-design.md` — SDL-shaped C++ (graphics+copy, 2 groups, explicit layout), Vulkan + WebGPU backends, PBR-ready, bindless-ready
- Build order: `docs/implementation-plan.md` — learn-while-you-build milestones
- Testing: `docs/testing.md` — what we run, what others do, WebGPU gap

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

## Builds

One CMake binary dir holds one toolchain, so native and web live in separate
dirs. (Ninja Multi-Config only shares Debug/Release *configurations* within
one toolchain — it can't mix `c++` and `em++`.) Native uses the Vulkan backend
only; the browser build targets Emscripten + WebGPU (`src/rhi/webgpu/`). Both
share `src/core`, shaders, and `src/platform/sdl_main.cpp`.

```
# native: configure once (Multi-Config), then pick --config per build
cmake -B build
cmake --build build --config Debug --target triggle    # or --config Release
ctest --test-dir build -C Debug

# web: configure once with emcmake, then build + serve
emcmake cmake -B build-web -G Ninja
cmake --build build-web
python3 -m http.server -d build-web 8000   # open http://localhost:8000/triggle.html

# web tests: Node.js >= 22 (CDP driver) + Chromium with WebGPU/SwiftShader
# (or set TRIGGLE_CHROMIUM=/path/to/chromium; entries skip when unavailable)
ctest --test-dir build-web
```

SDL3 for the browser build comes from the emsdk port's own zip with the
size-strip patch in `platform/web/` (same approach as the `learn_webgpu_sdl3`
prototype).

clangd follows the repo-root `compile_commands.json` symlink. Every build
checks it and switches to the tree just built (last-built wins), so normally
you do nothing; flip explicitly with cmake (which refreshes that build dir
first) after configuring or when switching without building:

```
cmake -DCLANGD_DB=build -P cmake/clangd_use.cmake
cmake -DCLANGD_DB=build-web -P cmake/clangd_use.cmake
```
