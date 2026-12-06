# Current test structure

Factual inventory of how triggle tests rendering today (native + web), as of
December 2026. No recommendations here — the comparative research and the
restructure conclusion live in `docs/render_test_research.md`. This file is
the deeper companion to `docs/testing.md` (which keeps the milestone-tagged
suite table and run commands).

## Post-restructure addendum (wave 1+2)

The inventory below is the pre-restructure record (line citations included);
it is kept as-is for history. Waves 1+2 resolved §6 as follows:

1. **Triplicated pixel math / quintuplicated constants** — triangle constants
   now live in `src/platform/triangle_scene.h`; the native suites share
   `tests/pixel_baseline.h`, and the barycentric expected-color math is gone.
2. **Native pixel test never ran the app** — the real app has a test-mode
   entry (`--test-capture`); `vulkan_app_triangle`/`vulkan_app_resize` render
   through `sdl_main`'s draw path and their baselines byte-match the gtest
   ones at the same size.
3. **Python hard dependency with silent drop** — the Python harness is
   deleted; the Node CDP driver is Node-gated with a loud `message(WARNING)`
   when Node or Chromium is missing, and entries skip with exit 77.
4. **Hand-maintained protocol stack** — the RFC 6455 client, PNG codec,
   base64 repack, swizzle, and flip are gone from the driver: the backend
   emits a normalized top-down RGBA8 payload and the driver is thin transport
   + FNV-1a + baseline compare.
5. **One capture per page** — captures are repeatable; each
   `capture_requested` transition triggers one capture on the same document.
6. **Stringly typed, unversioned contract** — one versioned
   `window.__triggle_test` object (interface v1) replaces the `__triggle_*`
   globals.
7. **Skip-heavy resize testing** — runtime resize via
   `resize_requested`/`resize_applied` at frame boundaries; no page re-init.
8. **Fragile barycentric assertions** — replaced by FNV-1a hash-vs-baseline
   plus the blank/coverage check.
9. **Present path never validated** — accepted limitation, unchanged.
10. **Duplicated shader validation / native-only artifact check** — a single
    `spirv-val` (build time); `shader_artifacts_wgsl` is registered for web
    builds; the standalone default artifact dir is no longer hardcoded.
11. **No CI** — still deferred; runs are manual CTest.

## 1. Suite inventory and registration

Framework: GoogleTest (`v1.16.0`, `FetchContent`, native-only —
`cmake/dependencies.cmake:3,46-52`). Every test file includes `gtest.h`
directly and links `GTest::gtest_main`; there is no shared harness header and
no custom `main()` (`cmake/tests.cmake:8-10,20,29-32`).

| CTest entry | Sources | Requires | Labels | Timeout |
|---|---|---|---|---|
| `core` | `board_test.cpp` (13 cases), `camera_test.cpp` (4) | none (no GPU) | — | default |
| `rhi_cpu` | `rhi_handle_test.cpp`, `rhi_cmd_state_test.cpp`, `rhi_layout_test.cpp` | generated `quad_shaders` | — | default |
| `shader_artifacts` | `tests/check_shader_artifacts.cmake` (`cmake -P`) | slang artifacts + `spirv-val` | — | default |
| `vulkan_software` | `rhi_vulkan_triangle_test.cpp`, `rhi_vulkan_resize_test.cpp` | Lavapipe ICD found at configure time | `vulkan;software` | 60 s |
| `webgpu_software` | `tests/webgpu_software.py` | Python 3 + headless Chromium + SwiftShader | `webgpu;software` | 180 s |
| `webgpu_resize` | same harness, `--sizes 800x600,640x480,320x240,1024x768,800x600` | same | `webgpu;software` | 240 s |

Registration is split by toolchain: `CMakeLists.txt:90-94` includes
`cmake/tests.cmake` (native entries) only when `NOT EMSCRIPTEN`, and
`cmake/web_tests.cmake` only for Emscripten builds.

Conditional/silent registration:

- `vulkan_software` only exists when a Lavapipe ICD resolves: env override
  `TRIGGLE_VULKAN_TEST_ICD`, else `VK_ICD_FILENAMES`, else a `find_file`
  over the standard ICD dirs and the Vulkan SDK
  (`cmake/tests.cmake:46-80`). The test then runs with
  `SDL_VIDEODRIVER=offscreen` plus the ICD (`:73`).
- The web tests silently *do not exist* when CMake cannot find Python 3 —
  `cmake/web_tests.cmake:7-11` prints a status line and returns, so CTest
  shows nothing rather than a skip.
- No CI workflow files exist in the repo (no `.github/`); execution is manual
  CTest per `docs/testing.md:18-21`.

`shader_artifacts` (`tests/check_shader_artifacts.cmake`) verifies that the
reflection JSON, SPIR-V, embedded SPV header, and WGSL all exist and agree:
SPIR-V magic/alignment (`:101-107`), `spirv-val --target-env vulkan1.3`
(`:109-116`), byte-for-byte embedded-header vs module (`:118-134`), the UBO
reflection contract (192 B, 16 B alignment, exact offsets, binding 0)
(`:136-204`), entry points (`:206-235`), PNC vertex inputs (`:237-260`), and
WGSL group/binding + column-major storage (`:262-280`). `spirv-val` also runs
once at shader build time (`cmake/shaders.cmake:73-85`), so validation
happens in both places. The script's standalone default artifact dir is the
hardcoded `${quad_root}/build/shaders` (`tests/check_shader_artifacts.cmake:4-7`);
CTest passes explicit `-D` paths. The check is registered native-only, so the
WGSL produced in a web build is never covered by it.

## 2. Coverage per test

- `core` — board topology/order/placement matrix, claim/score/turn, replay
  determinism, terminal rules, edge ownership; camera pick rays, orbit/zoom,
  aspect handling. Pure logic, no GPU.
- `rhi_cpu` — handle generation/retire/reclaim and exhaustion; `Cmd`
  bind-state machine error latching; layout facts (`PncVertex` 40 B,
  `PnuvVertex` 32 B, `QuadGlobalUniform` 192 B with exact offsets,
  `RHI_CMD_VERSION == 2`, pipeline desc flags).
- `vulkan_software` — the real Vulkan backend under SDL offscreen + Lavapipe:
  triangle pixel assertions and a resize sequence (`640x480 → 320x240 →
  1024x768 → 333x777`, `resize(0,0)` failure, recover).
- `webgpu_software` / `webgpu_resize` — the actual built app
  (`triggle.html`) in headless Chromium + SwiftShader via CDP, asserting the
  same pixel math as Vulkan, at one and five surface sizes.

## 3. Vulkan pixel test: window control, capture, assertions

### Window and draw

The fixture forces the SDL offscreen video driver, creates a 320×240
`SDL_WINDOW_VULKAN` window, initializes `VulkanDevice`, uploads one PNC
triangle (R/G/B vertices at NDC `(-0.75,-0.5)`, `(0.75,-0.5)`, `(0,0.75)`)
with identity view-projection, and records a single clear+draw pass with
clear color `{0.02, 0.02, 0.04, 1}`
(`tests/rhi_vulkan_triangle_test.cpp:127-290`). The window exists only to
satisfy the surface/vulkan-instance chain — there is no visible output.

### Capture: a private swapchain-readback seam

There is no public capture API. The test snapshots the *submitted swapchain
image before present* through a friend-struct shim:

```cpp
struct VulkanDeviceTestAccess {
  static RErr readback_swapchain(VulkanDevice& device, VulkanSwapchainReadback& readback, bool& supported) {
    return device.readback_swapchain(readback, supported);
  }
};
```

(`tests/rhi_vulkan_triangle_test.cpp:19-23`; the private method and `friend`
declaration are `src/rhi/vulkan/vk_device.h:43-47`, implementation
`src/rhi/vulkan/vk_device.cpp:1774-2013`.) It barriers the image
`PRESENT_SRC_KHR → TRANSFER_SRC_OPTIMAL`, `vkCmdCopyImageToBuffer` into a
persistently mapped staging buffer, barriers back, and memcpys to
`readback.pixels` (`src/rhi/vulkan/vk_device.cpp:1895-1953`). Only BGRA8/RGBA8
sRGB swapchains are accepted; missing transfer-src support sets
`supported = false` and the test calls `GTEST_SKIP()`
(`tests/rhi_vulkan_triangle_test.cpp:283-288`). The seam is compiled into
the production library — there is no `#ifdef` test build.

### Assertions (the barycentric scheme)

After readback, four "outside" near-corner points must equal
`encode_srgb(CLEAR_COLOR)` within `CLEAR_TOLERANCE = 2/255`
(`:298-311`); four "inside" points must match the barycentrically
interpolated vertex color, sRGB-encoded, within `COLOR_TOLERANCE = 4/255`
(`:313-332`), plus channel-dominance and a near-gray centroid check
(`:336-340`). The expected-color math (`:98-120`):

```cpp
std::array<float, 3> barycentric_weights(const NdcPosition& position) {
  const NdcPosition& bottom_left = VERTEX_POSITIONS[0];
  const NdcPosition& bottom_right = VERTEX_POSITIONS[1];
  const NdcPosition& top = VERTEX_POSITIONS[2];
  const float denominator =
    (bottom_right.y - top.y) * (bottom_left.x - top.x) + (top.x - bottom_right.x) * (bottom_left.y - top.y);
  const float bottom_left_weight =
    ((bottom_right.y - top.y) * (position.x - top.x) + (top.x - bottom_right.x) * (position.y - top.y)) / denominator;
  const float bottom_right_weight =
    ((top.y - bottom_left.y) * (position.x - top.x) + (bottom_left.x - top.x) * (position.y - top.y)) / denominator;
  return {bottom_left_weight, bottom_right_weight, 1.0F - bottom_left_weight - bottom_right_weight};
}

std::array<float, 4> expected_triangle_color(const VulkanSwapchainReadback& readback, const SamplePoint& point) {
  const std::array<float, 3> weights = barycentric_weights(pixel_to_ndc(readback, point));
  std::array<float, 4> linear_color{};
  for (size_t vertex = 0; vertex < weights.size(); ++vertex) {
    for (size_t channel = 0; channel < linear_color.size(); ++channel) {
      linear_color[channel] += weights[vertex] * VERTEX_COLORS[vertex][channel];
    }
  }
  return encode_srgb(linear_color);
}
```

Interpolation happens in linear space, then a hand-written `linear_to_srgb`
(`:55-70`) encodes it, so the single `4/255` tolerance must absorb both
rasterization sample-position differences and the encode. Inside points are
hardcoded integer fractions of the surface (e.g. `height * 11 / 24`) whose
non-negative weights are themselves asserted (`:323-326`).

`rhi_vulkan_resize_test.cpp` duplicates this entire helper block, resource
setup, draw, and assertion set verbatim (`:19-131,248-350`) — a second copy of
the same math (`barycentric_weights` again at `:109`) — then renders a 320×240
baseline, walks the resize sequence, and re-validates each frame
(`:376-407`).

## 4. WebGPU harness: `tests/webgpu_software.py`

Stdlib-only Python (`:31-46`), registered by CTest
(`cmake/web_tests.cmake:13-34`). Unlike the Vulkan test it drives the *actual
built app* served over a local ephemeral HTTP server (`:86-117`).

### Launch and control

- Chromium discovery: `--chromium` / `$TRIGGLE_CHROMIUM` / PATH names;
  missing binary → exit 77 (`:100-109,840-847`).
- Launch flags include `--use-angle=swiftshader`,
  `--enable-unsafe-webgpu`, `--ignore-gpu-blocklist`, fresh profile, retrying
  `--headless=new` then `--headless` (`:155-196`); DevTools port is learned
  from the `DevToolsActivePort` file (`:138-152`).
- The harness speaks CDP over a *hand-written RFC 6455 WebSocket client*
  (`:220-336`). Methods used: `Page.enable`, `Runtime.enable`,
  `Page.addScriptToEvaluateOnNewDocument` (sets
  `window.__triggle_readback_enabled = true` before page scripts run,
  `:865-873`), `Runtime.evaluate` for all polling, `Emulation.
  setDeviceMetricsOverride` for window sizing (`:733-737`), `Page.navigate`
  (`:757-761`).
- Readiness: poll `window.__triggle_error` / `window.__triggle_frames` until 3
  frames rendered (`:339-368`).

### Readback protocol (app-side seam)

The C++ backend exposes test hooks via `EM_ASM` globals, compiled into the
normal web build and gated only at runtime by the JS flags
(`src/rhi/webgpu/webgpu_device.cpp:316,1015`):

| Global | Written by | Read by |
|---|---|---|
| `__triggle_readback_enabled` | CDP pre-load script | `configure_surface` (`webgpu_device.cpp:316`) |
| `__triggle_capture_requested` | Python (`webgpu_software.py:417`) | `submit` gate (`webgpu_device.cpp:1015`) |
| `__triggle_readback_{status,base64,width,height,row_pitch,format,error}` | C++ map callback (`:220-253`) | Python (`:394-427`) |
| `__triggle_frames` / `__triggle_ready` | `sdl_main.cpp:363-368` | Python readiness |
| `__triggle_error` / `__triggle_device_error` | `sdl_main.cpp:105`, device callback (`:181-192`) | Python diagnostics |

When enabled, `configure_surface` creates an offscreen texture in the sRGB
counterpart of the surface format (`:99-110,338-357`), the render pass
targets it instead of the canvas (`:430-446`), and `present()` is a no-op
(`:1074-1077`). On capture request the backend copies the texture into a
mapped `CopyDst|MapRead` buffer with 256-byte-aligned rows
(`:1009-1043`), then serializes the mapped bytes as base64 in 0x8000-byte
chunks into `__triggle_readback_base64` with status `1` (`:212-249`); failure
paths write statuses `-1/-2/-3` plus an error string (`:199-254`).

Python polls status every 50 ms, pulls the payload in five
`Runtime.evaluate` calls, decodes base64, repacks rows to tight RGBA with a
BGRA→RGBA swizzle when the format demands it (`:438-472`), round-trips it
through its own PNG encoder+decoder as a self-check (`:475-575,786-794`),
flips vertically to match Vulkan's bottom-up rows, and asserts.

### Assertions

The pixel math is a line-by-line Python port of the C++ test —
`linear_to_srgb`, `encode_srgb`, `pixel_to_ndc`, and the same
`barycentric_weights` (`:588-632`), with identical constants and tolerances
(`:57-70`). `check_readback` (`:635-700`) applies the same outside/inside/
dominance gates and adds one web-only check: fewer than 1% of sampled pixels
differing from clear fails as a blank frame (`:689-698`).

### Resize and exit codes

Per extra size the harness first tries a *runtime resize*
(`Emulation.setDeviceMetricsOverride` + direct `canvas.width/height` writes,
2 s probe, `:764-773,809-818`). Because the Emscripten SDL window is
fixed-size (`src/platform/sdl_main.cpp:68-78`; docstring `:16-23`), this
usually fails and it permanently switches to *page re-initialization*:
navigate a fresh document at the target metrics and wait for a changed
`__triggle_document_token` (`:747-761,896-905`). If even re-init reports the
wrong geometry it raises `ResizeUnsupportedError` → exit 77. Exit codes: 0
pass, 1 failure, 77 skip (`:25-26`); CTest maps 77 via `SKIP_RETURN_CODE`
(`cmake/web_tests.cmake:19,32`).

## 5. Web vs native build differences

- Root CMake selects `rhi_webgpu` (compiled with `--use-port=emdawnwebgpu`,
  static SDL3, custom `--shell-file platform/web/shell.html`) and skips
  `rhi_vulkan` and all native test executables (`CMakeLists.txt:35-56,90-94`).
- Shaders compile to WGSL on web vs SPIR-V + reflection native
  (`cmake/shaders.cmake:16-88`).
- The app window is fixed 800×600 non-resizable on web vs `SDL_WINDOW_RESIZABLE`
  native (`src/platform/sdl_main.cpp:33-34,68-78`); size comes from the CSS
  canvas at creation, which is why re-init is the reliable resize path.
- The shell page shows a WebGPU-unavailable fallback message
  (`platform/web/shell.html:21-34`) but takes no part in the test protocol.

## 6. Factual constraints and pain points

1. **Pixel math is triplicated, constants quintuplicated.** The barycentric/
   sRGB/expected-color helpers exist verbatim in
   `tests/rhi_vulkan_triangle_test.cpp:98-120`,
   `tests/rhi_vulkan_resize_test.cpp:109-131`, and as a Python port in
   `tests/webgpu_software.py:588-632`. The triangle constants (clear color,
   vertex colors, vertex positions, tolerances) appear at those three sites
   plus the app's own draw setup (`src/platform/sdl_main.cpp:224-235`) and
   clear color (`:344-347`) — five places to edit for one geometry change.
2. **The native pixel test never runs the app.** `rhi_vulkan_tests` rebuilds
   the device, buffers, shader, and draw itself
   (`tests/rhi_vulkan_triangle_test.cpp:129-226`), duplicating
   `sdl_main.cpp:224-286`, while the web harness drives the real built app.
   The two suites therefore cover different slices at different depths.
3. **Python is a hard configure-time dependency with silent drop.** No
   Python 3 → no web tests in CTest at all (`cmake/web_tests.cmake:7-11`),
   not even a skip entry. A present-but-WebGPU-incapable Chromium is a
   failure (exit 1), only a missing binary skips (`:840-847`).
4. **The harness hand-maintains a protocol stack.** RFC 6455 WebSocket client
   (`:220-319`), PNG encoder + full decoder (`:475-575`), base64 transport,
   BGRA→RGBA swizzle, vertical flip, and hardcoded WebGPU format enums
   (`:72-77`) — each a place where the two sides of the seam can drift, and
   none shared with the C++ tests.
5. **One capture per page.** The backend's `readback_done` is cleared only by
   an actual size change in `resize()` (`src/rhi/webgpu/webgpu_device.cpp:692-696`);
   the JS `reset_readback` only clears JS fields, so a second same-size
   capture on one document is not possible — the harness works around it by
   navigating per size.
6. **The JS↔wasm contract is stringly typed and unversioned.** Magic global
   names in `EM_ASM` blocks, read back with literal strings, no shared
   schema; the status set `1/-1/-2/-3` is duplicated on both sides.
7. **Skip-heavy resize testing.** Runtime-resize probe, permanent switch to
   re-init, three skip/abort families (missing Chromium, geometry mismatch,
   Vulkan transfer-src unsupported → `GTEST_SKIP`).
8. **Barycentric assertions are fragile by construction.** Hardcoded sample
   fractions whose non-negative weights are themselves asserted, expected
   colors interpolated in linear space then sRGB-encoded inside one flat
   `4/255` tolerance — any change to triangle shape, sample point, aspect,
   or encode curve touches several coupled assumptions at once
   (`tests/rhi_vulkan_triangle_test.cpp:313-340`, `tests/webgpu_software.py:655-687`).
9. **The present path is never validated.** In readback mode the render pass
   targets the offscreen texture and the canvas is never presented
   (`src/rhi/webgpu/webgpu_device.cpp:430-446,1074-1077`); on the Vulkan side
   the snapshot happens pre-present. Browser canvas color-space conversion is
   untested by design (`docs/testing.md:45-46`).
10. **Duplicated shader validation and a native-only artifact check.**
    `spirv-val` runs at build time and again in `shader_artifacts`
    (`cmake/shaders.cmake:73-85`, `tests/check_shader_artifacts.cmake:109-116`);
    the check's WGSL assertions never run against a web build's WGSL, and its
    standalone default dir is hardcoded `build/shaders` (`:4-7`).
11. **No CI.** No workflow files in the repo; everything runs manually via
    CTest (`docs/testing.md:18-21`, `README.md:35-42`).
