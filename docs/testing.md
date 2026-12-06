# Testing: what we run, what others do

## Triggle's suite

| CTest entry | Milestone | Source | What it proves |
|---|---|---|---|
| `core` | m0 | `tests/board_test.cpp` (13) + `tests/camera_test.cpp` (4), GoogleTest | 17 cases: TC-01 topology/order, TC-02 placement matrix, TC-03 claim/score/turn, TC-04 replay determinism, TC-08 terminal rules, camera rays/orbit/zoom. No GPU. |
| `rhi_cpu` | m1 | `tests/rhi_{handle,cmd_state,layout}_test.cpp`, GoogleTest | 3 cases on CPU-side RHI logic: handle generation/retirement, `Cmd` bind-pipeline-resets-groups state machine, explicit layout facts. No GPU. |
| `vulkan_software` | m1 | `tests/rhi_vulkan_triangle_test.cpp` + `tests/rhi_vulkan_resize_test.cpp` (2 cases) | Real Vulkan backend under SDL offscreen + Lavapipe: renders the canonical triangle through the public capture interface, normalizes to tight RGBA8 sRGB top-down, and compares an FNV-1a 64 hash against committed per-size baselines plus a blank/coverage sanity check. Also covers resize/suspend/recover (`640x480 → 320x240 → 1024x768 → 333x777`, `resize(0,0)` skip, recover). Public RHI unchanged. |
| `vulkan_app_triangle` | m1 | `triggle --test-capture vulkan_app_triangle --test-size 320x240 --frames 3` | App test-mode through the real `sdl_main` draw path under SDL offscreen + Lavapipe: renders the canonical triangle with the production pipeline, captures via the public interface, and asserts the shared FNV-1a baseline/blank check (byte-identical to the `vulkan_software` baseline at the same size). |
| `vulkan_app_resize` | m1 | `triggle --test-capture vulkan_app_resize --test-size 320x240 --test-resize 640x480,320x240,1024x768,333x777 --test-zero-resize --frames 7` | App test-mode walks resize/suspend/recover at each size through the real draw path, asserting one baseline per size. |
| `shader_artifacts` | m1 | `tests/check_shader_artifacts.cmake` | Native: SPV magic/size + embedded-header byte-match + reflection contract: PNC 40 B / PNUV 32 B / UBO 192 B with exact offsets. No `libslang` linked by the app. `spirv-val` runs at shader build time, not duplicated here. |
| `shader_artifacts_wgsl` | m1 | `tests/check_shader_artifacts.cmake` (WGSL-only mode) | Web build: validates the generated WGSL (group/binding + column-major storage). `spirv-val` stays at shader build time, not duplicated in CTest. |
| `webgpu_software_node` | m1 | `tests/web/driver.mjs` | Node CDP driver loads `build-web/triggle.html` in headless Chromium + SwiftShader, drives the versioned `window.__triggle_test` contract v1, hashes the backend-normalized top-down RGBA8 readback with FNV-1a 64, and compares against WebGPU-specific baselines plus the blank/coverage check. Skips (exit 77) when Chromium is unavailable. |
| `webgpu_resize_node` | m1 | `tests/web/driver.mjs --sizes` | Same driver at `800x600,640x480,320x240,1024x768,800x600`, each applied through the contract's `resize_requested`/`resize_applied` on one document; one baseline per distinct size. |
| `webgpu_driver_mock` | m1 | `tests/web/driver.mjs` against `tests/web/mock_page.html` | Driver self-test: serves the contract-v1 mock page and exercises navigate/serve/readback/hash plumbing without a GPU. Registered only when Node.js >= 22 is found. |

The `Milestone` column keeps the historical tag for each test even though the
CTest entry names no longer carry it; see `docs/implementation-plan.md` for the
milestone definitions.

Run native: `cmake --build build --config Debug --target triggle tests rhi_tests rhi_vulkan_tests && ctest --test-dir build -C Debug`
(and the same with `Release`). Run web after `cmake --build build-web`:
`ctest --test-dir build-web`. The web tests need Node.js >= 22 (for the global
`WebSocket` used by the CDP driver) and `chromium-browser` with
WebGPU/SwiftShader (or `TRIGGLE_CHROMIUM=/path/to/chromium`); CTest reports
the entries as skipped (exit 77) otherwise.

## Readback, not screenshots

`webgpu_software_node`/`webgpu_resize_node` cover `WebGPUDevice` end to end through the
real built app. Headless Chromium on this box can create a SwiftShader adapter
and render the triangle, but compositor screenshots of WebGPU canvases come
back blank/white, and `canvas.toDataURL()`/`drawImage()` read transparent
pixels. The harness instead uses the web analog of the Vulkan capture
interface.

Both backends publish one versioned contract, `window.__triggle_test`
(interface v1, pinned in `docs/test_restructure_plan.md`):

- The app publishes lifecycle state: `frames` (+1 per successful
  submit+present), `ready`, `error`, `device_error`.
- Before page scripts run, the Node driver (`tests/web/driver.mjs`) sets
  `readback_enabled`; to capture it sets `capture_requested`, and the backend
  writes `readback = { status: 1, width, height, base64 }` on the next submit.
  Every false→true transition captures again, so one document can be sampled
  repeatedly (the old one-capture-per-page limit is gone).
- `readback.base64` is **backend-normalized**: tight `W*H*4` RGBA8,
  sRGB-encoded, **top-down** rows. The backend does the row repack, BGRA→RGBA
  swizzle, and vertical flip; no consumer repacks rows or swizzles.
- Runtime resize uses the same object: the driver sets
  `resize_requested = { width, height }`; the app applies it at a frame
  boundary (`SDL_SetWindowSize` + `device.resize`), publishes
  `resize_applied`, and clears the request. No page navigation or re-init.
- Chromium rejects sRGB canvas formats, so the offscreen target uses an sRGB
  format to mirror the Vulkan sRGB swapchain; the pipeline's color-target format
  follows it only in test mode. The production canvas stays `rgba8unorm`.

Each normalized frame is hashed with FNV-1a 64 and compared against a committed
`tests/baselines/<name>_<WxH>.txt` file with four whitespace-separated tokens:
`<width> <height> rgba8_srgb <hash-hex>`. Baselines are per backend: Lavapipe
and SwiftShader hashes differ by design, so there is no cross-backend equality
check. The Node driver and the native app apply the same normalization
contract and FNV-1a 64 hash, so the web hashes match the committed baselines
without regeneration.

A blank/coverage sanity check samples every 8th pixel and fails if fewer than
1 percent differ from the canonical clear color by more than 10 (per channel,
0-255 scale), so a blank or black frame cannot be blessed.

Artifacts for human inspection are PPM files written under the build tree's
`test_artifacts/`: the native app writes `<stem>_<WxH>.ppm`, the Node driver
writes `<label>_<index>_<WxH>.ppm`. Update flow: run with
`TRIGGLE_UPDATE_BASELINES=1` to rewrite the baseline and PPM artifact, inspect
the artifact, then re-run without the environment variable. On a compare
mismatch both hashes and the artifact path are reported.

This exercises the real pipeline, shader, buffers, and draw calls; it does not
validate the browser's canvas color-space conversion or the present/compositor
path (an accepted limitation).

## Generating and inspecting golden frames

The PPM artifacts above are the human-checkable half of every baseline. To
regenerate them (both backends are deterministic software rasterizers, so the
hash should reproduce; if it does not, the Lavapipe/Chromium toolchain moved —
inspect the artifact before re-blessing):

```bash
# native (Lavapipe): rewrites baselines + PPMs in build/test_artifacts/
cmake --build build --config Debug --target triggle rhi_vulkan_tests
TRIGGLE_UPDATE_BASELINES=1 ctest --test-dir build -C Debug -R "vulkan_software|vulkan_app"

# web (SwiftShader): rewrites baselines + PPMs in build-web/test_artifacts/
cmake --build build-web
TRIGGLE_UPDATE_BASELINES=1 ctest --test-dir build-web
```

Ad-hoc frames with a custom stem/size, without touching the committed
baselines (a fresh stem writes the artifact even in compare mode):

```bash
# native: the app's test-mode entry (ICD path as reported at configure time)
SDL_VIDEODRIVER=offscreen VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json \
  build/triggle --test-capture my_frame --test-size 512x384 --frames 3
# artifact: build/test_artifacts/my_frame_512x384.ppm
# add TRIGGLE_UPDATE_BASELINES=1 to also bless tests/baselines/my_frame_512x384.txt

# web: the Node driver
node tests/web/driver.mjs --serve-dir build-web --page triggle.html \
  --label my_frame --sizes 512x384 --artifact-dir /tmp/opencode/triggle_frames
# add TRIGGLE_UPDATE_BASELINES=1 to write the baseline too
```

PPM opens in any browser or GIMP; convert for convenience:

```bash
magick build/test_artifacts/vulkan_triangle_320x240.ppm /tmp/frame.png
```

## How other engines/libs test rendering

- **raylib** — no test runner at all. CI is a per-platform *build* matrix only
  (`build_{linux,macos,windows,android,webassembly,cmake,examples_*}.yml`) plus
  CodeQL/clang-tidy/API-parse checks
  ([workflows](https://github.com/raysan5/raylib/tree/master/.github/workflows)).
  Examples are the visual verification. Lesson: build-matrix-only is a
  respected floor; we already clear it on two toolchains.
- **sokol** — `tests/compile/` builds every header (C and C++) across backends
  including `SOKOL_DUMMY_BACKEND`; `tests/functional/` runs `utest.h` suites
  headless with the dummy backend forced
  (`sokol_gfx_test.c` asserts `sg_query_backend() == SG_BACKEND_DUMMY`)
  ([tests](https://github.com/floooh/sokol/tree/master/tests)). Headless API/
  state-machine coverage via a null backend; pixels are validated by samples,
  by eye. This is the closest analog to our `rhi_cpu`.
- **SDL** — ships `test/testautomation_*.c` suites including `render`, `video`,
  `pixels`, and `surface`, designed to run under dummy/offscreen video drivers
  ([test/](https://github.com/libsdl-org/SDL/tree/main/test)). Our Lavapipe
  pixel test follows the same headless-driver idea one level down (real
  backend, software rasterizer, readback assertions).
- **Dawn** — three levels in `src/dawn/tests/`: unit tests, `end2end/`
  (dozens of suites run against every backend, with explicit SwiftShader
  software-adapter handling in `DawnTest.cpp`), and `webgpu-cts/` (a browser
  runner executing the official WebGPU CTS in real browsers). This is the model
  for our missing piece: software-rasterizer end-to-end plus in-browser CTS.
- **Godot** — every Linux CI leg runs the built-in suite headless
  (`godot --headless --test`, including ASan/UBSan/TSan builds) and installs
  `mesa-vulkan-drivers` (software Vulkan/Lavapipe) for the project/export
  tests that need a GPU
  ([linux_builds.yml](https://github.com/godotengine/godot/blob/master/.github/workflows/linux_builds.yml)).
  Same shape as ours: headless-always unit tests, software rasterizer where
  pixels are required.

## Recommended next steps (not started)

1. Run `core` + `rhi_cpu` under Emscripten via node
   (`-sENVIRONMENT=node`), so the shared logic is also exercised on the web
   toolchain.
2. Add a canvas-screenshot or WebGPU CTS leg when a Chromium/Dawn setup can
   capture WebGPU canvas layers headlessly; the current web test uses readback.
