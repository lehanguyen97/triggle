# Test restructure implementation plan

Execution plan for the restructure approved in
`docs/render_test_research.md` (conclusion section). Current state lives in
`docs/current_test_structure.md`. Standing decisions: assertions are
hash-vs-blessed-baseline first (golden-image diff later), the Python harness
is replaced by a Node driver, barycentric math is gone (Set A), no CI yet.

## Status snapshot

- Set A (hash baselines, shared triangle constants, no barycentric) —
  **done**.
- Wave 1 (native public capture interface + app test-mode; web contract v1
  with repeatable captures and runtime resize; Node CDP driver) — **done**.
- Wave 2 (integration: Node driver parity against the existing baselines,
  Python harness deleted, docs updated) — **done**.
- Wave 3 (golden-image diff + CI) — **remaining future work**, not started.
- The earlier "Set B / Set C" items are **folded into the waves below**
  (repeatable captures, versioned contract, runtime resize → wave-1 web
  task; cmake wiring fixes → distributed to the cmake-owning tasks) so the
  seam work is done once, inside the restructure, instead of twice.

## Pinned contract: web test interface v1

Both the web backend (wave 1) and the Node driver implement exactly this.
One object on the page, created by the app before first use; the driver
never reads any other `__triggle_*` global.

```js
window.__triggle_test = {
  version: 1,
  // lifecycle, written by the app
  frames: 0,            // +1 after each successful submit+present
  ready: false,          // true after first successful present
  error: null,           // string if app/device init failed
  device_error: null,    // string from the uncaptured-error callback
  // capture, driver -> backend; repeatable
  readback_enabled: false,   // driver sets true before page scripts (CDP
                             // addScriptToEvaluateOnNewDocument)
  capture_requested: false,  // driver sets true; backend captures on the
                             // next submit and writes `readback`
  readback: null,            // { status: 1, width, height, base64 } on
                             // success; { status: -1|-2|-3, error } on
                             // failure. base64 is W*H*4 tight RGBA8
                             // (sRGB-encoded values), TOP-DOWN rows — the
                             // backend normalizes (row repack, BGRA->RGBA,
                             // flip) so no consumer ever repacks rows or
                             // swizzles. Driver clears it to null after
                             // consuming.
  // resize, driver -> app; applied at frame boundary (no page re-init)
  resize_requested: null,    // driver sets { width, height }
  resize_applied: null,      // app sets { width, height } after resize
                             // completes, and clears resize_requested
};
```

Semantics: the backend may capture repeatedly (each `capture_requested`
transition triggers one capture — removes the one-capture-per-page coupling
in `webgpu_device.cpp`'s `readback_done`). `resize_requested` is polled by
the app each frame; the app sizes the canvas, calls `device.resize`, and
publishes `resize_applied` — making runtime resize work on the fixed-size
Emscripten SDL window without `Emulation`/re-init hacks. Status codes are
unchanged from the current seam; the payload is now **backend-normalized**
(tight top-down RGBA8, no `row_pitch`/`format` fields). The same top-down
convention applies to the native side (`tests/pixel_baseline.h`
`normalize_frame` flips to top-down, making `write_ppm` viewer-correct), so
**all baselines regenerate** in wave 1 via `TRIGGLE_UPDATE_BASELINES=1`
(native by T1, web by T2) — regeneration is expected; hashes are
row-order-sensitive by design.

## Pinned contract: native test interface (semantic)

Task 1 picks exact names per repo idioms; the semantics are fixed:

- Public (no friend struct), version-commented methods on the Vulkan
  device: capture the just-submitted frame into a host RGBA buffer
  (repeatable), plus a supported-query. The existing
  `readback_swapchain` implementation moves under this interface.
- App test-mode entry: the real `sdl_main` draw path renders N frames at a
  size, captures via the public interface, reuses `tests/pixel_baseline.h`
  (FNV-1a, baseline files, PPM artifacts, blank-check) to self-assert, and
  exits non-zero on failure / `TRIGGLE_UPDATE_BASELINES=1` regenerates.
- Registered in CTest like every other test; the GoogleTest fixtures keep
  covering API-level behavior, but the pixel scenarios run through the app
  path.

## Waves and file ownership

Parallelism rule: a task only edits files it owns; anything else is
read-only reference. The reviewer (main session) resolves any drift.

| Wave | Task | Owns | Depends on |
|---|---|---|---|
| 0 (done) | Set A | see status snapshot | — |
| 1 | **T1 native spine**: public Vulkan capture interface, app test-mode entry (native + the web-side `__triggle_test` publishing in `sdl_main.cpp`, both toolchains), top-down normalization + native baseline regeneration | `src/rhi/` headers, `src/rhi/vulkan/*`, `src/platform/sdl_main.cpp` (native regions), `cmake/tests.cmake`, `tests/pixel_baseline.h` (extend), new native runner + baselines | Set A landed + reviewed |
| 1 | **T2 web backend**: implement contract v1 in `WebGPUDevice` (versioned object, repeatable captures, backend-normalized top-down payload) + `__triggle_test` lifecycle publishing and frame-boundary resize application in `sdl_main.cpp`'s web regions; migrate the Python harness to consume v1 so nothing breaks mid-flight; regenerate web baselines | `src/rhi/webgpu/*`, `src/platform/sdl_main.cpp` (web/EM_ASM regions only — T1 concurrently edits the native regions, use anchored edits), the legacy Python harness (protocol consumption only) | Set A landed + reviewed |
| 1 | **T3 Node driver** (parallel-safe: validates against a mock page implementing contract v1, so it does not wait on T1/T2) | `tests/web/*` (new: driver, mock page, mock baselines), `cmake/web_tests.cmake` (register node tests, loud `message(WARNING)` when Python or Node is missing, register WGSL artifact check for web builds), `tests/check_shader_artifacts.cmake` (WGSL-optional mode; drop the duplicate CTest-level `spirv-val` — build-time validation stays; fix the hardcoded `build/shaders` default) | contract above; E2E-validated against the mock page |
| 2 | **Integration** (after wave-1 review): full native + web suite runs; delete the legacy Python harness and the legacy `__triggle_*` globals **only after** the Node driver passes the same scenarios (triangle + resize at all five sizes); update `docs/testing.md`, `docs/current_test_structure.md`, `README.md`, statuses in `docs/render_test_research.md` | all (single task, me reviewing) | wave 1 |
| 3 (deferred) | **Golden-image diff**: committed golden frames per backend+size, per-pixel threshold + max-different-pixels (three.js parameters as the starting point), diff artifacts; then CI (Lavapipe native, headless Chromium web) | new `tests/golden/`, tooling, `.github/workflows/` (CI only when requested) | wave 2 |

## Validation gates

- Every task: build native (`cmake --build build --config Debug`) and web
  (`cmake --build build-web`), run the CTest entries it touched, run the
  baseline update + compare cycle, and report commands + outcomes.
- T1: `vulkan_software` scenarios pass through the app path; zero friend
  seam usage in new code; grep confirms no `__triggle_readback_status`
  writes outside contract v1.
- T2: `webgpu_software`/`webgpu_resize` still pass on v1; a second capture
  on the same document works (the old one-capture limitation); runtime
  resize honored without page navigation.
- T3: `node --check` clean; CDP launch/serve/navigate/poll smoke test
  against the current `build-web` page; new CTest entries skip with exit 77
  semantics when Node/Chromium are missing; WGSL artifact check registered
  and passing on the web tree.
- Wave 2: parity run — Node driver green on all scenarios, then and only
  then delete the Python harness.

## Explicitly out of scope for this plan

- CI workflow files (user deferred).
- Testing the browser present/compositor path (accepted limitation,
  documented in the research conclusion).
- Any change to `rhi_cpu`/`core` suites (sokol-style CPU tests are already
  the right shape).
