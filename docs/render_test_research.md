# Render test research: how other engines test (and what triggle should do)

Comparative research on automated rendering/window/capture testing in Godot,
raylib, sokol, three.js, and bgfx, collected December 2026 and verified
against upstream sources (each leg was researched by a subagent, then
spot-checked against the actual upstream files; the few claims verified only
by citation and not re-fetched independently are marked *reported*).

Companion documents: `docs/current_test_structure.md` (triggle's inventory
today) and `docs/test_restructure_plan.md` (implementation plan).

## Godot

### Overall approach: headless unit tests, no pixels

- C++ tests use vendored **doctest**, live in `tests/` plus per-module
  directories, and run via `scons tests=yes && ./bin/godot --test` — the engine
  binary itself is the test runner
  ([docs](https://docs.godotengine.org/en/stable/engine_details/architecture/unit_testing.html)).
- The test runner registers a `DisplayServerMock` that inherits
  `DisplayServerHeadless`, forces a 1920×1080 window, and makes
  `RasterizerDummy` current
  ([tests/display_server_mock.cpp](https://github.com/godotengine/godot/blob/master/tests/display_server_mock.cpp)).
  `[SceneTree]`-tagged tests run against that mock rendering server. **No
  engine-side test asserts on rendered pixels.**
- GDScript regression tests are doctest-driven golden-*text* tests
  (`modules/gdscript/tests/scripts` + `*.out` expected-output files,
  regenerable with `--gdscript-generate-tests`).
- `--quit-after N` stops after N main-loop iterations
  ([main.cpp](https://github.com/godotengine/godot/blob/master/main/main.cpp));
  `--write-movie` records fixed-FPS AVI/OGV/**PNG image sequences**+WAV
  ([movie_writer_pngwav.cpp](https://github.com/godotengine/godot/blob/master/servers/movie_writer/movie_writer_pngwav.cpp)) —
  deterministic frame *output*, not an assertion framework.

### Window control and capture are public engine APIs

- `--headless` = `--display-driver headless --audio-driver Dummy`. The
  headless display server stores `window_set_size` in a member (initial
  64×64), returns it from `window_get_size`, no-ops `window_set_position`,
  reports `has_feature() == false`, and offers only the `dummy` rendering
  driver
  ([display_server_headless.h](https://github.com/godotengine/godot/blob/master/servers/display/display_server_headless.h)) —
  verified directly. `RenderingServer` functions return dummy values
  headless ([RenderingServer docs](https://docs.godotengine.org/en/stable/classes/class_renderingserver.html)).
- Capture chain: `await RenderingServer.frame_post_draw;
  get_viewport().get_texture().get_image()` → `Image.save_png()`. Headless
  returns null/empty (dummy texture storage); **Web/GLES3 performs a
  synchronous `glReadPixels` via a temporary framebuffer**
  ([texture_storage.cpp](https://github.com/godotengine/godot/blob/master/drivers/gles3/storage/texture_storage.cpp)).
- On Web, `DisplayServer.window_set_size` maps to
  `godot_js_display_desired_size_set()`, subject to
  `canvas_resize_policy` (0 = JS-controlled canvas, 1 = engine resizes on
  start/size-calls, 2 = full-window default)
  ([config.js](https://github.com/godotengine/godot/blob/master/platform/web/js/engine/config.js));
  fullscreen must be requested from an input callback.

### Web testing reality: compile-only

- `web_builds.yml` builds `template_release` with/without threads (Emscripten
  6.0.12) and uploads artifacts — **no run, no test, no browser** (verified
  from the workflow file). No job in Godot's CI graph launches a browser.
- C++ tests need an editor/tools build; the Web CI builds export templates, so
  the artifacts could not even run `--test` as-is.
- The godot-style loop we want — offscreen display server + software Vulkan,
  fixed time steps, screenshots at predefined moments, comparison against
  reference images, manual-inspection flagging, artifact upload — is **still
  an open proposal**:
  [godot-proposals#1760](https://github.com/godotengine/godot-proposals/issues/1760)
  ("currently there's no possibility to automatically test any GUI and
  rendering related code"), open since 2020 (verified).
- What CI *does* hash: the Linux project-export action runs the test project
  with `--write-movie ...png` from folder/PCK/ZIP and pipes the PNGs through
  `md5sum | md5sum --check`
  ([action.yml](https://github.com/godotengine/godot/blob/master/.github/actions/godot-project-export/action.yml)) —
  verified: as written, `md5sum --check` validates each file against *its
  own* digest line, so it does **not** actually cross-compare the runs,
  despite the comment claiming they must match. The *intent* (PR
  [godot#109146](https://github.com/godotengine/godot/pull/109146)) was a
  hash-equality check of rendered movies across export modes.
- Linux CI (verified): every matrix leg runs
  `$bin --headless --test --force-colors`; `mesa-vulkan-drivers` (Lavapipe)
  is installed only for the project-test/export legs, which run under Xvfb
  ([linux_builds.yml](https://github.com/godotengine/godot/blob/master/.github/workflows/linux_builds.yml)).
- Discussion on #1760 (verified) is directly relevant to hash baselines:
  a contributor reports frame captures "vary wildly between video cards and
  even different driver versions", so 1:1 or fuzzy >95% comparisons fail
  unless baselines come from the same environment; the maintainers point at
  perceptual tools (dssim, [Wronski's "How (not) to test graphics
  algorithms"](https://bartwronski.com/2019/08/14/how-not-to-test-graphics-algorithms/))
  and warn about "alarm fatigue".

### Third-party Godot test frameworks

None of the popular frameworks ships image/pixel-diff assertions: GUT's
assertion list has no image check (snapshot testing open since 2021,
[Gut#259](https://github.com/bitwes/Gut/issues/259)); gdUnit4 has no Image
assert (open [#655](https://github.com/godot-gdunit-labs/gdUnit4/issues/655),
draft [PR#1065](https://github.com/godot-gdunit-labs/gdUnit4/pull/1065);
capturing the viewport from gdUnit4 "returns an empty texture");
GoDotTest suggests manual screenshots in `[Failure]` hooks only.

**Takeaway.** Godot's lesson for triggle is structural: window control and
frame capture are *public, documented engine interfaces* that any client
(including a test) may call, and headless-always unit tests plus software
rasterizers are the CI shape. The full capture-and-compare loop is still
aspiration there — nobody in C/C++ engine land has shipped it.

## raylib

No test suite: no `tests/` directory, `enable_testing()` with zero
`add_test()` registrations (*reported*: verified by grepping the release
tarball; consistent with the workflows), and CI is a per-platform **build
matrix** — examples are compiled, never run
([workflows](https://github.com/raysan5/raylib/tree/master/.github/workflows)).
`build_cmake.yml` literally runs `ctest` with nothing registered (verified
from the workflow). The optional `rexm test` runs examples for two frames and
greps logs for warnings — a smoke check, not in CI. Useful primitives exist
but have no harness: `SetConfigFlags(FLAG_WINDOW_RESIZABLE/HIDDEN)`,
`SetWindowSize`, `ToggleFullscreen`;
`TakeScreenshot`/`LoadImageFromScreen`/`GetImageColor`/`ExportImage`
([raylib.h](https://github.com/raysan5/raylib/blob/master/src/raylib.h));
and **automation events** (`StartAutomationEventRecording`,
`PlayAutomationEvent`) for deterministic *input* replay. WASM is build-only
in CI. **Takeaway:** this is the floor (build matrix + examples), not a
model; triggle already clears it.

## sokol

Real functional tests, no pixels: `tests/functional/` runs `utest.h` suites
that force `SOKOL_DUMMY_BACKEND` (verified:
[force_dummy_backend.h](https://github.com/floooh/sokol/blob/master/tests/functional/force_dummy_backend.h))
and, per backend, assert **API call sequences and resource lifetimes against
mock libraries** (e.g. D3D11 live-object counts, fault injection).
`tests/compile/` is a header compile matrix. There is **no CPU readback
API** in `sokol_gfx` (`sg_copy_image_to_image` is GPU-to-GPU), **no
programmatic resize** in `sokol_app`, and **no headless app mode**; web
builds are compile-only
([test_emscripten.sh](https://github.com/floooh/sokol/blob/master/tests/test_emscripten.sh)).
**Takeaway:** this is the shape of our `rhi_cpu` — assert state machines and
API contracts without a GPU. Nothing to copy beyond what we already have.

## three.js

The only library researched with a true, in-CI **browser render regression
suite** — and the closest model for what triggle wants.

- Unit tests (QUnit) run in a headless browser via
  `test/unit/puppeteer.unit.js` waiting on `window._QUnitStats`.
- E2E screenshot regression (`test/e2e/`): fixed viewport 400×250 logical,
  800×500 physical, `page.screenshot()` → box-filter downscale → compare
  against committed JPEG baselines. Verified from
  [puppeteer.js](https://github.com/mrdoob/three.js/blob/dev/test/e2e/puppeteer.js)
  and [image.js](https://github.com/mrdoob/three.js/blob/dev/test/e2e/image.js):
  per-pixel normalized squared RGB distance, `pixelThreshold = 0.1`, fail
  when `differentPixels > maxDifferentPixels = 0.1`% of the frame.
- Determinism by injection (verified from
  [deterministic-injection.js](https://github.com/mrdoob/three.js/blob/dev/test/e2e/deterministic-injection.js)):
  seeded `Math.random`, `Date.now`/`performance.now` frozen to 0,
  `requestAnimationFrame` gated behind `window._renderStarted`/
  `_renderFinished`, frozen video playback, and a **`window.TESTING = true`
  flag the app itself reads**.
- CI (verified from
  [ci.yml](https://github.com/mrdoob/three.js/blob/dev/.github/workflows/ci.yml)):
  5-shard E2E matrix; installs `mesa-vulkan-drivers` + `xvfb`; Chrome runs
  **non-headless under Xvfb** with WebGPU-on-Vulkan via
  `--enable-unsafe-webgpu --enable-features=Vulkan
  --disable-vulkan-surface` and `VK_DRIVER_FILES=lvp_icd.x86_64.json`
  (Lavapipe — not SwiftShader).
- Failure UX: actual/expected/diff JPEGs written and uploaded as artifacts;
  a black screenshot triggers a SIGKILL browser restart and up to two
  retries; `npm run make-screenshot` regenerates baselines; a maintained
  exception list excludes known-flaky examples (~620 baselines *reported*).

**Takeaway:** golden images + threshold diff + human-blessed regeneration +
determinism injection + a software rasterizer in CI. This is the end-state
for triggle's assertions.

## bgfx

Build-only CI (`tools --version` is the only runtime check), but the
engine-side primitives are exemplary: **headless is a first-class mode** —
`Init.swapChain.nwh = NULL` (or the verified
[`50-headless`](https://github.com/bkaradzic/bgfx/blob/master/examples/50-headless/headless.cpp)
example: zero-size swapchain, offscreen framebuffer,
`BGFX_TEXTURE_BLIT_DST|BGFX_TEXTURE_READ_BACK` texture, `bgfx::blit`, async
`bgfx::read` returning the completion frame, spin `bgfx::frame()`, write
TGA). `bgfx::requestScreenShot` + `CallbackI::screenShot` is the
screenshot path; `entry::createWindow/setWindowSize/toggleFullscreen` handle
windowing (HTML5 entry stubs are no-ops). **No comparator exists anywhere.**
**Takeaway:** capture/readback as a *public, documented, exampled*
capability — exactly the stance triggle's RHI should take.

## Cross-library summary

| | raylib | sokol | three.js | bgfx | Godot |
|---|---|---|---|---|---|
| Official render tests | none | dummy-backend + mocks, no pixels | **screenshot regression, in CI** | none (headless example only) | none (proposal open) |
| Window control | full API, untested | `sapp_desc` only; no resize API | fixed Puppeteer viewport | `Init`/entry layer; headless first-class | public DisplayServer/Window API |
| Capture/readback | `TakeScreenshot` etc. | **none** | `page.screenshot` | `bgfx::read` + `requestScreenShot` | viewport `get_image()`; headless null |
| Pixel assertion | none | none | **threshold diff vs goldens** | none | none |
| Web build tested | build-only | build-only | **browser CI (its native form)** | build-only | build-only |
| Browser in CI | no | no | **yes (Xvfb + lavapipe)** | no | no |

## Conclusion: what triggle should do

Synthesizing the references against `docs/current_test_structure.md` §6:

1. **Promote the seams to one public, versioned test interface on the
   device** — `capture_frame()` (offscreen target + async readback; both
   backends already contain the machinery), resize control, frame-ready
   signaling. The Vulkan friend-struct (pain #2's seam) and the stringly
   typed `__triggle_*` globals (pain #6) become one documented contract per
   backend. This is the Godot/bgfx lesson: window control and capture are
   engine API, not test-only hacks.
2. **Give the app a test-mode entry point** (`--frames N` already exists as
   a seed): headless run that renders N frames, captures via the public
   interface, asserts against the baseline, exits with a status code. Native
   tests then exercise the **real app draw path** (closing pain #2), and the
   same entry compiled into the web build means **the wasm asserts itself**.
3. **The external web driver becomes pure plumbing — in Node, not Python.**
   Launch Chromium, set device metrics, drive the versioned control object,
   read the app's result + artifact. No base64 PNG transport parsing, no PNG
   codec, no pixel math in the driver language — deleting pains #3, #4, #6
   wholesale instead of maintaining them.
4. **Determinism in test mode** (three.js lesson): freeze time, gate the
   frame loop, exact "frame N captured" signaling instead of timeout-based
   polling; runtime resize as a first-class request in the contract instead
   of probe-and-reinit (pain #7).
5. **Assertions, staged as approved**: hash-vs-blessed-baseline now (Set A —
   matches Godot's actual md5 practice, with the #1760 caveat that baselines
   are environment-pinned and regeneration is expected when Lavapipe or
   Chromium/SwiftShader move), evolving to three.js-style golden images +
   per-pixel threshold + max-different-pixels once hashes prove too
   environment-sensitive. Artifacts for human inspection are part of both
   stages.
6. **Accepted, documented limitation:** the present/compositor path is not
   validated (Godot accepts the same; three.js only tests it because its
   "app" is the DOM). Browser canvas color-space conversion remains out of
   scope for the offscreen-readback tests.

**Phasing** (detailed in `docs/test_restructure_plan.md`): Set A (hash
baselines + dedup, done) → wave 1 (native public interface + app test-mode;
web versioned contract + repeatable capture + runtime resize; Node CDP
driver, done) → wave 2 (integration, Python deletion after parity, docs,
done) → later (golden-image diff, CI with Lavapipe native + headless
Chromium web — the exact stack Godot's and three.js's CI install).
