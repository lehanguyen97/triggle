# Triggle game-component architecture

**Canonical source:** this file. The standalone visual companion is
[`game-architecture.html`](game-architecture.html); the HTML links back here and must not introduce a
different ownership model or runtime flow.

This is an architecture document, not an implementation report. It defines a minimal path from the
current C++ declarations to a playable, unlit prototype while preserving the contracts in
[`game-spec.md`](game-spec.md), [`implementation-plan.md`](implementation-plan.md), and
[`rhi-design.md`](rhi-design.md).

## 1. Evidence, status vocabulary, and decisions

### 1.1 Current-tree evidence

The observations below describe the inspected working tree, including its existing uncommitted user
changes. They are not inferred from the milestone documents.

| Evidence | What exists now | Consequence |
| --- | --- | --- |
| `CMakeLists.txt` | SDL3 and GLM declarations plus one `core` static library containing `board.*`, `picking.h`, and `board_debug.*`. | There is no executable, shader build rule, backend target, or test target. |
| `src/core/board.h` | Data types plus declarations for `Board(n, tokens_per_player = 21)`, `pieces_remaining`, `finished`, `has_scoring_move()`, `winners()`, placement, centers, and orientations. | **Interface only**, not a working Board; `board.cpp` remains empty. |
| `src/core/board.cpp` | Empty file. | None of the Board declarations has a definition here. |
| `src/core/picking.h` | `PickRay`, `PickHit`, `PegPicker`, and a declared `AnalyticPegPicker`; no `picking.cpp`. | Picking behavior is **interface only**. The approved backend/mapper split below still needs to be reflected in code. |
| `src/core/board_debug.cpp`, `.h` | Bodies for ASCII board and placed-band/edge-owner views. | **Implemented** debug helpers, but no repository tests exercise them. |
| `src/`, `shaders/`, `assets/` | Only the five core files above; shader and asset directories are empty. | No camera, SDL application, scene, mesh generator, renderer, RHI header, backend, shader, real asset, or test implementation exists. |

No current component is described as runnable or production-ready. The external prototypes discussed in
§6 were inspected as source only; they were not built, run, or treated as conformance evidence.

### 1.2 Status vocabulary

- **implemented** — a definition exists in the current tree. This does not imply test coverage or production readiness.
- **interface only** — a current header declares the type or operation, but the required implementation is absent.
- **designed** — behavior is specified in existing project documents or is an explicit approved decision in this document; code is absent.
- **proposed** — a concrete component/decomposition is recommended here, but is not an existing API or a separate user-approved implementation plan.
- **external prototype** — source exists on `origin/wasm-go` or in an authorized sibling repository, not in the current build. Existence is not a quality or compatibility guarantee.

“Deferred” describes scope, not a different implementation status.

### 1.3 Fixed architecture decisions

1. SDL3 owns the application lifecycle. Game rules do not know about SDL, windows, frames, or GPU devices.
2. `Board` is the sole owner of rules and topology. It has no scene entity, mesh, GPU, collider, physics-world, animation, or dirty-render flag.
3. Raw SDL gestures are separated from semantic game actions. Right-drag orbits, wheel zooms, and left click/drag drives the same candidate pipeline.
4. A peg pair enumerates **all** legal candidates. Zero rejects, one commits, and multiple wait for explicit selection plus confirm; cancel and reset never invent a move.
5. Board-local anchors plus prototype asset descriptors create initial scene transforms. Runtime transform propagation belongs to `Scene`; later animation, not `Board`, writes animated local transforms.
6. Generic primitive generation is Board-free. Board-aware mesh building and Board-to-scene mapping are separate adapters.
7. Picking has a generic `RaycastBackend` and a game-level `PegPicker`. Stable collider/entity IDs connect them without exposing physics APIs to game rules.
8. Accepted moves, not `Board::band_dirty`, drive presentation synchronization. Placed bands, claimed markers, score/token/turn/terminal text, and relevant blockers update after `place_band` succeeds.
9. The first renderer has one unlit solid-color backend and one main color/depth pass. `rhi::Device`/`rhi::CommandBuffer`/`rhi::RenderPass`/`rhi::CopyPass` follow `rhi-design.md` v2 (`namespace rhi`); PBR and additional passes are not prototype prerequisites.
10. The first playable slice uses SDL window-title/console feedback and an explicit reset key. It does not require a UI framework or real asset system.
11. `Board` owns the official 21-token terminal state and winner queries. `GameSession` rejects selection and placement once finished; only explicit reset starts a new game, and minimal winner/shared-winner text is presentation output rather than a rich win screen.
12. Final static-mesh blockers use the approved simple CPU collision-mesh backend behind `RaycastBackend`. An optional Box3D/Jolt/Bullet-style adapter remains a pluggable path behind that interface, not an integration; no physics engine or its types enter `core`.

## 2. Layers, ownership, and dependency direction

### 2.1 End-to-end component map

Arrows show calls, ownership, or data in the labeled direction; they do not imply that the destination
owns the source.

```text
SDL3 Application --events/timing--> InputController --orbit/zoom--> Camera
       |                                  |
       |                                  +--left gesture + PickRay--> GameSession --owns--> Board
       |                                                                |
       |                                                                +--pick_peg--> PegPicker
       |                                                                                  |
       |                                                                                  +--> RaycastBackend
       |
       +--window/resize--> RHI Device/Surface

Board --anchors/topology, read-only--> BoardScenePresenter
PrimitiveMeshFactory --> BoardMeshBuilder --CPU mesh data--> BoardScenePresenter
Prototype asset descriptors -----------> BoardScenePresenter
GameSession --accepted move/reset------> BoardScenePresenter
BoardScenePresenter --entities/local transforms--> Scene
BoardScenePresenter --mesh updates-------------> RenderResources
BoardScenePresenter --collider updates---------> RaycastBackend

Scene --entities/world transforms--> RenderExtractor
Camera --view_proj-----------------> RenderExtractor
RenderExtractor --DrawContext------> UnlitRenderer --CommandBuffer/resources--> RHI Device
```

The high-level dependency rule is **platform composition → game/presentation adapters → pure data and
rules**. Backend APIs enter only their adapters. In particular, `core/Board` does not include SDL,
Vulkan, WebGPU, a physics engine, scene headers, or rendering headers.

### 2.2 Ownership boundaries

- `SdlApplication` owns the SDL window, normalized-event queue, monotonic clock state, top-level objects, and shutdown order.
- `GameSession` owns one `Board` and semantic interaction state, including the finished-state selection/placement lock. `InputController` owns raw button/gesture phase, not a second Board or selection model. Explicit reset is the only new-game action.
- `Scene` owns stable `EntityId` records, hierarchy, local/world transforms, visibility, and visual mesh/material references. It does not own GPU buffers.
- `BoardScenePresenter` owns Board-index-to-entity/collider maps and `bands_dirty`, `markers_dirty`, `preview_dirty`, and `feedback_dirty`. These flags never enter `Board`.
- `RenderResources` owns typed `rhi::Handle` (`rhi::Buffer`, `rhi::Texture`, `rhi::Shader`, `rhi::BindGroupLayout`, `rhi::BindGroup`, `rhi::GraphicsPipeline`) lifetimes through `rhi::Device`; `rhi::Device` outlives all of them and its `rhi::Surface`.
- `PegPicker` owns the collider-to-peg mapping and borrows a `RaycastBackend`. The backend owns collider records, not `Board`.
- `EntityId`, `ColliderId`, and game mesh/material IDs are distinct stable domains. Reused IDs need generations; raw vector positions and `rhi::Handle` values are not gameplay identity.
- Render extraction and drawing borrow scene/resource state for one frame. They do not retain mutable Board pointers or mutate game state.

### 2.3 Transform rule

Treat the positions and triangle centers supplied by the Board contract as **logical board-local spawn
anchors**, despite older prototype comments calling similar values “world” positions. At startup/reset,
`BoardScenePresenter` combines those anchors with prototype asset metadata (mesh choice, color, local
offset/scale) and the board root to create scene-local transforms. `Scene` computes world transforms.

During the static first prototype, only startup/reset performs this spawn mapping. Preview colors/visibility
and mesh contents may change without changing Board anchors. When animation is later enabled, an
`AnimationSystem` becomes the sole per-frame writer of animated local transforms; `Scene` then propagates
world transforms, and collider transforms are synchronized before picking. `Board` remains unchanged.

## 3. Component inventory

### 3.1 Platform, input, rules, and feedback

| Component | Responsibility and ownership | Allowed dependencies | Status |
| --- | --- | --- | --- |
| `SdlApplication` | `SDL_AppInit/Event/Iterate/Quit`; window, event queue, resize/minimize, monotonic `dt`, `rhi::create_device_async` + `tick_fn` swap (`tick_boot` -> `tick_frame`), `rhi::Surface`, composition root, idempotent partial-init cleanup. | SDL3; public interfaces of session, camera, presenter, renderer, and `rhi::Device`. | **designed** (`sdl_main.cpp` is planned; no code) |
| `InputController` | Normalize SDL input; track press/release, drag threshold, focus loss; route right-drag/wheel to camera and left click/drag to session; request confirm/cancel/reset. | SDL event data, `Camera`, `GameSession`, `PickRay`; no Board mutation or RHI. | **proposed** |
| `GameSession` | Own `Board`; selected/hovered peg, pending pair, filtered candidates/cursor; click/drag convergence; unique commit, ambiguous confirm/cancel; block selection/placement when finished; explicit reset; return accepted-move information. | Board public API, `PegPicker`, value types; no SDL, Scene, RHI, physics, or UI. | **proposed** |
| `Board` | Pegs/index, candidate bands/triangles, placed bands, edges/used pegs, scores/current turn, `pieces_remaining[4]` and `finished`; `Board(n, tokens_per_player = 21)` plus pure `has_scoring_move()`/`winners()` and ordered `place_band` mutation including terminal evaluation. | C++ standard library and GLM only. | **interface only** (`board.cpp` empty) |
| `Camera` | Orbit state and clamps, view/projection, positive-size aspect updates, framebuffer-pixel → `PickRay`. | GLM and `PickRay`; no SDL, Board, renderer, or physics. | **designed** (planned in M0/M2; no code) |
| `BoardDebug` | ASCII counts, peg usage, bands, and edge owners for pure-logic inspection. | Board read-only and string streams. | **implemented**, untested in-repository |
| Score/token/turn/game-over feedback | Format claimed count, scores, remaining tokens, current player, `finished`, `winners()` (including shared winners), candidate instructions, and explicit-reset hints to SDL title/console. | Application reads a session/Board snapshot; no framework. | **designed** for first slice |

`InputController` handles raw gesture phase; `GameSession` handles meaning. A left press records the start
pixel and picked peg. Crossing the drag threshold makes it a board drag, never an orbit. Right-drag always
orbits and never starts a band. Focus loss or an interrupted release cancels the active raw gesture and
preview. Mouse picking uses the current camera and actual framebuffer pixels; a zero-sized viewport
produces no ray.

Once `Board.finished` is true, camera orbit/zoom may continue, but input does not begin a band selection
and every `can_place` is false. The successful finishing move has already cleared semantic selection.
`winners()` drives minimal title/console output; only explicit reset replaces the finished Board and
re-enables selection.

### 3.2 Geometry, scene, and rendering

| Component | Responsibility and ownership | Allowed dependencies | Status |
| --- | --- | --- | --- |
| `PrimitiveMeshFactory` | Generate Board-free local CPU primitives: solid-color hex fan/plane, peg quad/disc/sprite, one band-segment quad, and claimed-triangle marker. No placement or uploads. | CPU vertex/index types and math; no Board, Scene, or RHI. | **proposed** |
| `BoardMeshBuilder` | Apply the game-spec formats to Board data: board fan corners, all placed-band quads, and claimed markers using Board positions/orientations. Rebuild small dynamic arrays as needed. | Board read-only, `PrimitiveMeshFactory`, PNC/index types; no GPU or Scene. | **designed** (named in game spec; no code) |
| Prototype asset descriptors | Small built-in table of primitive mesh, color, offset/scale, and collider role/radius. This is metadata, not an asset manager. | Plain values and game mesh IDs. | **proposed** |
| `BoardScenePresenter` | Spawn/reset entities from anchors + descriptors; maintain stable mappings; request mesh uploads; own move/preview/feedback dirty flags; register/update relevant colliders. | Board read-only, `BoardMeshBuilder`, `Scene`, `RenderResources`, abstract collider registration. | **proposed** |
| `Scene` | Entities, hierarchy, local/world transforms, visibility, visual mesh/material refs; transform propagation. | GLM, stable IDs, metadata; no Board, SDL, RHI, or physics API. | **proposed** |
| `RenderResources` | Own CPU-to-GPU resource translation and all typed `rhi::Handle` destruction; select SPIR-V vs WGSL via `device.backend()`; provide unlit mesh/pipeline/bind-group lookups. | `rhi::Device`, CPU mesh data, shader blobs/layouts; no Board rules. | **proposed** |
| `RenderExtractor` + `DrawContext` | Read Scene and Camera; emit transient global data and `RenderObject` list with transforms, mesh/material IDs, visibility, and sort keys. | Scene/Camera read-only and resource metadata; no Board mutation or backend API. | `DrawContext` **designed**; extractor **proposed** |
| `UnlitRenderer` | Sort/record the DrawContext through one main `rhi::RenderPass` (and `rhi::CopyPass` uploads); bind Triggle's `group 0 = global` / `group 1 = material` convention and per-object `push_uniform` transforms; no game decisions. | `DrawContext`, `RenderResources`, `rhi::Device`/`rhi::CommandBuffer`/`rhi::RenderPass`/`rhi::CopyPass`. | **proposed** |
| `rhi::Device` / `rhi::CommandBuffer` | Reusable `namespace rhi` v2: async bootstrap (`create_device_async`), decoupled `Surface`, generational typed handles, `BindGroupLayout`/`BindGroup`, `CopyPass`/`RenderPass`/`ComputePass`, `push_uniform`, `submit` presenting swapchain, async `Readback`, deferred destruction. | `SDL_Window*` at `create_surface`; Vulkan or WebGPU only inside the selected backend. | **designed** by `rhi-design.md` v2; no current header/backend |

For the first runnable scene, a shared solid-color octagonal peg disc is sufficient; a quad or billboard
sprite can use the same factory without adding an asset system. Peg visuals and peg pick radius are
separate metadata. Bands remain three quads per placed band, and claimed markers use the three Board peg
positions plus the specified orientation. Small aggregate meshes for placed bands and claimed markers keep
entity IDs stable and avoid per-move entity churn.

### 3.3 Picking and collision

| Component | Responsibility and ownership | Allowed dependencies | Status |
| --- | --- | --- | --- |
| `PickRay` / `PickHit` / `PegPicker` | Public game-facing ray and miss/hit result; map a relevant generic hit to a peg or no peg without mutating Board. | `RaycastBackend`, collider-to-peg map, Board indices as plain values. | Current API **interface only**; mapper role **designed** |
| `RaycastBackend` | Ray queries over stable `ColliderId` records with optional `EntityId`, layer/mask, role, and nearest nonnegative `t`; support static peg targets and mesh blockers; future transform updates by ID. | Math, collision shapes/mesh data, stable IDs; no Board, SDL, RHI, or game turn logic. | **designed** approved split |
| `AnalyticRaycastBackend` | Lightweight static analytic spheres (and simple test colliders if useful), deterministic nearest-hit behavior, no simulation. | `RaycastBackend` contract only. | **designed** early/test backend; current `AnalyticPegPicker` declaration is **interface only** |
| Static mesh raycast implementation | Approved final-blocker technology: simple CPU collision meshes (simplified triangles/BVH or equivalent); register static meshes and later update transforms. | `RaycastBackend`; concrete spatial library hidden in adapter. | **designed**; still required before claiming final mesh-blocker support |
| Optional engine adapter | Box3D/Jolt/Bullet-style ray queries behind the same backend; no required world step or physics types outside it. | One explicitly selected external library in an optional target. | **proposed**, deferred |

`RaycastHit` carries at least `t`, `ColliderId`, and optional `EntityId`; layer/role data must allow the
picker to query peg targets and relevant blockers without unrelated decorations. `PegPicker` requests the
nearest relevant result. If it is a mapped peg, return that peg; if a blocker is nearer, return no peg. It
must never skip a nearer blocker and select a peg behind it. Preserve the game-spec rules for initial
overlap (`t = 0`), non-normalized nonzero directions, and lowest peg index on equal-`t` peg hits. Stable
backend tie-breaking is by `ColliderId`; the game mapper retains the peg-index conformance rule. A proposed
conservative blocker-wins equal-`t` policy needs an explicit conformance case before mesh blockers land.

The analytic backend is enough to bring up input and run sphere tests, but **not enough for final static
mesh blockers**. A fake scripted backend tests blocker mapping early; a real mesh backend must pass the same
`PegPicker` cases plus occlusion. The approved final-blocker technology is a simple CPU collision-mesh
backend; the optional Box3D/Jolt/Bullet-style adapter stays a pluggable later path behind the same contract
and is not integrated in v1. Static registration needs no physics simulation step. Future animation
adds `set_transform(ColliderId, transform)` synchronization, not a Board or GameSession physics dependency.

The existing `AnalyticPegPicker : PegPicker` declaration combines backend and game mapping. Since it has no
definition or callers, implementation should refactor that unimplemented shape into the split above while
preserving the public `PegPicker.pick_peg` behavior expected by the game spec.

### 3.4 Later layers

| Component | Role when promoted | Status/scope |
| --- | --- | --- |
| `AssetLibrary` | Real visual meshes, materials, node metadata, and separately authored/generated simplified collision meshes; visual and collider handles remain distinct. | **proposed**, deferred; external prototypes are references only |
| `AnimationSystem` | Writes animated scene-local transforms after game/state changes and before world-transform/collider/render synchronization. | **proposed**, deferred for first prototype |
| Retained UI/text | Candidate controls, richer scores, menus, and accessibility beyond SDL title/console. | `wasm-go` implementation is an **external prototype**; framework deferred |
| PBR/shadow/glTF/bindless/frame graph | Additional shaders, resources, passes, and optimization doors already anticipated by RHI docs. | Designed in existing docs to varying degrees; all deferred |

## 4. Required runtime flows

### 4.1 Startup and shutdown

1. `SDL_AppInit` initializes SDL video, creates the resizable backend-appropriate window, and initializes monotonic timing. Every failure path cleans up only successfully initialized objects.
2. `SdlApplication` constructs `Board(5)` with the default 21 tokens per player, `GameSession`, `Camera`, `InputController`, and empty Scene/presenter state. No GPU object is referenced by Board. Construction also computes initial terminal state, which matters for degenerate-board tests such as `Board(0)`.
3. `rhi::create_device_async` bootstraps the selected backend outside `rhi::Device` (no `Device::init()` and no readiness enum on `Device`). `SdlApplication` initializes `tick_fn = tick_boot` to poll `rhi::poll_bootstrap`; Vulkan settles synchronously while WebGPU settles asynchronously via `WGPUCallbackMode_AllowSpontaneous` with zero Asyncify/JSPI. Inside `on_ready`, `SdlApplication` stores `rhi::Device`, calls `create_surface(window)`, destroys the bootstrap token, initializes GPU resources, and swaps `tick_fn` to `tick_frame` so the hot path has zero readiness checks.
4. `RenderResources` selects the offline-compiled SPIR-V or WGSL artifact via `device.backend()` into single-field `rhi::ShaderDesc`, creates explicit `rhi::BindGroupLayout`/`rhi::BindGroup` handles (following Triggle's renderer-layer `group 0 = global`, `group 1 = material` convention), the PNC `rhi::GraphicsPipeline`, and the depth target, and records initial mesh uploads in a `rhi::CopyPass`. Runtime Slang compilation and `libslang` linkage are not used.
5. `PrimitiveMeshFactory` creates shared local primitives. `BoardMeshBuilder` creates the Board-aware fan and empty dynamic band/marker arrays.
6. `BoardScenePresenter` reads Board anchors/topology and prototype descriptors, creates stable entities and initial local transforms, uploads meshes through `RenderResources`, and registers peg colliders plus initial relevant blockers with stable IDs.
7. Positive framebuffer dimensions update Camera and the UI-free viewport. The presenter writes initial scores, remaining tokens, current turn, controls, and any construction-time `finished`/`winners()` result to the SDL title. Once `tick_fn` has swapped to `tick_frame`, `SDL_AppIterate` draws directly.
8. On quit, stop new work; destroy any active `rhi::Bootstrap`; release presenter/renderer resources and `rhi::Surface` before `rhi::Device`, draining deferred destruction in `~Device()`, then destroy the window and SDL. Native Vulkan waits/drains as required; browser WebGPU follows callback/refcount semantics with zero Asyncify/JSPI and no blocking fence wait.

### 4.2 Frame and input

1. `SDL_AppEvent` records quit, focus, and window changes and enqueues normalized input in arrival order. Resize is a pending request; pixel-size/display-scale changes are not Board events.
2. `SDL_AppIterate` computes monotonic `dt` (clamping a large pause for future animation), queries current pixel dimensions, and coalesces resize work. Hidden/zero-sized windows skip projection, picking, and drawing without division by zero.
3. `InputController` drains events in order. Right-drag/wheel updates Camera; left gestures use Camera’s `PickRay` and call `GameSession`; confirm/cancel/reset are semantic commands.
4. `GameSession` updates hover, selection, candidate cursor, or preview without mutating Board, except at a unique commit or confirmed ambiguous commit. A finished Board rejects new selection and placement while leaving camera controls available. Explicit reset replaces Board state and clears all gesture/candidate/terminal presentation state.
5. After every accepted move/reset, the application runs `BoardScenePresenter` synchronization **before the next pointer command** and before extraction. This updates changed meshes/entities/colliders and score/token/turn/`finished`/`winners()` feedback, keeping a later pick in the same ordered event batch on the new scene revision. Any remaining preview/feedback sync finishes before extraction. Rejected or unconfirmed candidates produce no move synchronization.
6. `RenderExtractor` reads current Scene + Camera into a transient `DrawContext`; `UnlitRenderer` sorts and records it.
7. In `tick_frame` (device guaranteed ready by construction), call `device.tick()` for housekeeping, and with a positive viewport record `acquire_command_buffer → acquire_swapchain(surface) → [CopyPass] → begin_render_pass → binds/push_uniform/draw_indexed → end → submit` (swapchain presentation is folded into `submit`). A null `CommandBuffer` is treated as device loss/an error. If `acquire_swapchain` returns an empty `SwapchainImage`, call `cancel(cmd)`, call/schedule `resize_surface`, and skip the frame without treating it as a game error.
8. `submit` tolerates suboptimal native present results; browser presentation occurs when the callback returns. Destruction requested during the frame is deferred and retired in `device.tick()` once referencing fences signal.

### 4.3 Successful move, including ambiguity

1. For selected endpoints `(a,b)`, call `Board.find_lines(a,b)` and retain every candidate for which `can_place` is true. Do not call a first-match query.
2. **Zero candidates:** reject without Board, score, turn, Scene, collider, or success-feedback mutation. Success-only selection clearing does not occur; Escape or an empty/invalid click cancels selection.
3. **One candidate:** revalidate `can_place`, call `place_band`, and continue only on success. Click-click and left-drag use this same path.
4. **Multiple candidates:** store the ordered candidates and selected cursor; show only the selected candidate preview and title instructions (for example, arrows/Tab to cycle, Enter to confirm, Escape to cancel). Cycling and cancel do not mutate Board. Confirm revalidates and takes the same commit path as a unique candidate.
5. `Board.place_band` alone performs the canonical ordered mutation: append the band; insert missing edges with first-placer ownership; mark used pegs; claim newly completed triangles for the pre-advance player in deterministic Board order, limited by `pieces_remaining[cur]`; update score and remaining tokens and record whether the placer exhausted them; advance `cur`; then set last-token victory or otherwise set `finished = !has_scoring_move()`; finally return `claimed`.
6. Only after success, `GameSession` clears selection/pending candidates and notifies the presenter with accepted-move information. The presenter sets its own dirty flags; `Board` gets no `band_dirty`.
7. `BoardScenePresenter` rebuilds the placed-band aggregate; when `claimed > 0`, rebuilds claimed markers; updates any colliders designated as blockers; and refreshes scores, remaining tokens, current turn, `finished`, and `winners()` through title/console output. The next extraction sees exactly one committed result, never a speculative candidate.
8. If the move finished the game, later selection/placement remains rejected. Presentation queries `winners()` rather than inferring a winner from the already-advanced `cur`; only explicit reset starts a new game.

### 4.4 Official game-over and acceptance anchors

The standard game gives each player 21 tokens. There are exactly two terminal conditions:

1. **Last-token victory:** placing a player's last token ends the game immediately, and that player is the sole winner, even if the same band completed additional triangles that could not be claimed.
2. **Scoring-move exhaustion:** after an accepted move, if no otherwise-legal candidate band would claim a previously unclaimed triangle, the game ends. Legal non-scoring bands do not prolong play. Every active player tied for the highest score is a shared winner.

The no-scoring condition also applies at construction, so a degenerate board with no candidates is already
finished. `finished` rejects all further `can_place`/`place_band` operations; reset is an explicit new-game
action, never automatic. `winners()` is empty during play and never uses current turn order to break a tie.
Input likewise does not begin a band selection once finished.

`has_scoring_move()` is a pure query: it returns false if finished and otherwise returns true exactly when
an otherwise-legal candidate band, ignoring the finished-state guard, would complete at least one previously
unclaimed triangle. Evaluate candidate missing edges plus current `edges`; do not mutate or speculatively
place a band. `check_triangles()` scans `tris` in deterministic Board order and stops at the placer's
remaining tokens. On multi-claim overflow, only the earliest triangles are claimed; the others remain
unclaimed because the last-token game ends immediately.

**TC-03, exactly:** on `Board(2)`, target `{(0,0),(1,0),(0,1)}` and place:

1. Player 0: `(-2,0),(-1,0),(0,0),(1,0)` → `claimed=0`, scores `[0,0]`, `cur=1`.
2. Player 1: `(0,-2),(0,-1),(0,0),(0,1)` → `claimed=0`, scores `[0,0]`, `cur=0`.
3. Player 0: `(-1,2),(0,1),(1,0),(2,-1)` → `claimed=1`, target `owner=0`, scores `[1,0]`, `cur=1`.

**TC-08:** run that TC-03 sequence on `Board(2,1)`. The third move places player 0's last token, so
`finished=true`, `pieces_remaining[0]=0`, and `winners()=={0}`; every later `can_place` is false.
Separately, `Board(0)` is finished at construction and `winners()=={0,1}` for the default two players,
demonstrating a shared score tie. A near-exhaustion fixture must also verify that legal non-scoring
candidates cannot prevent the terminal result and that all highest-scoring players win.

### 4.5 Scene/render synchronization

1. **Spawn/reset:** Board-local anchors + descriptors → presenter spawn mapping → entity local transforms → Scene world propagation → peg/blocker registration.
2. **Static prototype frames:** transforms remain scene-owned and static; selection/preview changes affect visual state, not Board anchors. Presenter mesh updates go through `RenderResources` before command recording.
3. **Extraction:** Scene world transforms + Camera `view_proj` + resource metadata become immutable frame draw data. Sorting by pipeline/material does not reorder game rules or IDs.
4. **GPU recording:** `UnlitRenderer` resolves game resource IDs to live typed `rhi::Handle`s, uploads dirty meshes via `rhi::CopyPass`, binds the unlit `rhi::GraphicsPipeline` and Triggle's global/material `rhi::BindGroup`s, supplies object transforms via `push_uniform`, draws indexed PNC meshes, and calls `end()` on the single main `rhi::RenderPass`.
5. **Picking order:** after camera/scene/collider synchronization and before handling the corresponding pointer command, so the ray and colliders describe the same scene revision.
6. **Later animated frame:** GameSession state → AnimationSystem local-transform writes → Scene world propagation → collider `set_transform` updates → picking → extraction/draw. Animation never writes Board anchors and no physics step is implicit.

## 5. First rendering contract

- Implement `rhi-design.md` v2 (`namespace rhi`) rather than inventing backend-specific game calls. Game code creates/records/submits through `rhi::Device`, `rhi::CommandBuffer`, `rhi::CopyPass`, and `rhi::RenderPass`; Vulkan/WebGPU headers stay in their backend.
- Start with **one** backend (Vulkan on Linux, otherwise the planned WebGPU path), one unlit Slang shader pair selected via `device.backend()` into single-field `rhi::ShaderDesc`, explicit `rhi::BindGroupLayout`/`rhi::BindGroup` following Triggle's renderer-layer `group 0 = global` / `group 1 = material` convention (renderer policy, not RHI policy), PNC (`40` bytes) `rhi::VertexBufferLayout`, indexed `rhi::IndexType::Uint16` geometry, and one color/depth `rhi::RenderPass`.
- Compile Slang offline to SPIR-V/WGSL plus hand-authored C++ layout headers. Validate `vec3` padding and bindings; do not parse WGSL at runtime or link `libslang`.
- Keep resource ownership in `RenderResources`; `bind_pipeline` resets groups, so global/material groups are rebound as required. Object transforms are render data, not Board state.
- Recreate size-dependent targets at a frame boundary via `resize_surface`. An empty `SwapchainImage` from `acquire_swapchain` means resize/hidden/zero-size recovery (`cancel(cmd)` + `resize_surface` + skip frame), not a failed move or a reason to mutate the session.
- Validate handles, pass state, resize/minimize, device-lost/error logging, deferred destruction, and clean shutdown with the backend’s available validation tooling. One visible frame is not proof of lifecycle correctness.

## 6. Prototype evidence and reuse

### 6.1 License and quality boundary

No root `LICENSE`/`COPYING` file was found in the `origin/wasm-go` tree or in either authorized sibling
repository. One file has separate terms: `vulkan-playground/assets/shader.slang` carries
`Copyright (c) 2025-2026, Sascha Willems` and `SPDX-License-Identifier: MIT`; literal reuse of that shader
must preserve its copyright/license notice and comply with the MIT terms, including modified copies. That
file-specific notice does not license the surrounding prototype. The Vulkan prototype also cites howtovulkan
and vulkan-guide provenance, and the WebGPU file cites LearnWebGPU. No comparable project-source notice was
found in the scans of `origin/wasm-go` or the WebGPU prototype.

The project owner has approved literal reuse and project-internal adaptation of the inspected prototype code
(owner decision, 2026-11-29), including modifying the generic Vulkan shader. That approval is owner-side
authorization, not an upstream license grant: the MIT notice above must be retained and followed in copied or
modified shader versions, upstream provenance citations (howtovulkan, vulkan-guide, LearnWebGPU) should be
preserved where applicable, and Sokol, cglm, cgltf, mathgl, FreeType, HarfBuzz, KTX, fastgltf, tutorial code,
and other dependency licenses are still audited separately before import. No dependency installation is
implied.

Every row below is an **external prototype** finding. None has been integrated or validated against the
current C++ contracts.

### 6.2 `origin/wasm-go` (read through `git show`; no checkout)

| Path (status: external prototype) | Concrete finding | Reuse decision and integration constraints |
| --- | --- | --- |
| `game/board.go` | Implements axial topology, legal placement, first-placer edges, claims, scores, and turns. | Useful topology/basic-placement checklist only. `FindLine` returns the first containing line, violating all-candidate selection. Its Up/Down construction comments are reversed relative to the current `r_min` rule, and generation order must be checked against TC-01. It predates `pieces_remaining`, `finished`, `has_scoring_move()`, `winners()`, deterministic token-limited claims, and both official terminal conditions. Go maps/iteration are not a determinism specification. |
| `game/game_input.go` | Click-click and drag share `tryPlaceBand`; dirty band/triangle flags live in `Game`, outside Board. | Reuse the convergence and presenter-side dirty-flag ideas. Do **not** reuse its first-line placement, immediate second-click clearing, or lack of ambiguous confirm/cancel/reset. Its gesture bindings differ from the current right-drag contract, and it has no finished-state selection lock or winner feedback. |
| `game/board_view.go`; `game/game_view_meshes.go` | UV-sphere factory, padded hex fan/border, 12-vertex/18-index band quads, preview quads, and claimed-triangle fills. | Strongest geometry reference for `PrimitiveMeshFactory`/`BoardMeshBuilder`; port and test the band math and per-edge owner colors. Board padding differs from the exact current fan contract, and `triVertices` contains a “try both” winding comment, so winding/orientation/AABB tests are mandatory. |
| `engine/camera/orbit.go`; `engine/camera/ray.go`; `engine/runtime/view.go` | Separates orbit math/clamps from event policy and generates screen rays from inverse view-projection. | Reuse the separation, not constants. Current distance clamp is `[4,25]`, not `[2,30]`; current gesture is right-drag. Go uses near NDC `z=-1`, while current GLM config uses zero-to-one depth (`z=0`); replace its 800×600 invalid-size fallback with no-ray behavior. |
| `engine/scene/scene.go`; `engine/render/server.go`; `engine/runtime/render_pipeline.go` | Stable node handles, local/world propagation, render-owned GPU handles, `PrepareFrame`, and scene/overlay/frame submission separation. | Reference for Scene ownership and extraction order. A C++ rewrite is required; the prototype couples Scene to renderer/backend, includes instancing/PBR/shadows/glTF, and has different handle/lifetime semantics. None is needed for first-slice parity. |
| `game/ui_overlay.go`; `engine/ui/{root,node,input,layout,flex,anchor_panel,window,text_input}.go`; `engine/draw2d/{context,renderer}.go`; `engine/runtime/ui_input_adapter.go` | Implemented retained tree with measure/place/paint, reverse-order hit testing, focus/text routing, scroll consumption, logical-vs-framebuffer coordinates, clipping, and model-to-label reconciliation. | Reuse ideas only if a real HUD is later approved. The layer depends on Go, Sokol draw paths, font services, native FreeType/HarfBuzz, browser JS text/DOM bridges, and Emscripten behavior. It is excessive for the prototype; SDL title/console remains the first choice. |
| `backend/src/main.cpp`; `backend/src/api_impl.cpp`; `engine/render/{command_buffer,pipeline_cache}.go` | Sokol lifecycle, flattened input transport, versioned command stream, bind reset on pipeline application, and pipeline caching. | Reference for explicit command/resource boundaries and DPI-aware event normalization. It is Sokol/WebGL/Metal plus CGO/two-WASM-memory plumbing, not SDL3 or the current Vulkan/WebGPU RHI. Do not copy its binary ABI or unchecked prototype parsers as production code. |

Overall `wasm-go` dependencies include Go 1.25.5, `go-gl/mathgl`, Sokol, cglm/cgltf, CGO/Emscripten
bridges, and native/browser-specific text stacks. The current C++/GLM/SDL/RHI direction makes wholesale
code import harder than focused conceptual porting.

### 6.3 `/home/ngle/workspace/vulkan-playground`

| Path (status: external prototype) | Concrete finding | Reuse decision and integration constraints |
| --- | --- | --- |
| `src/main.cpp`; `src/vk_context.{hpp,cpp}` | SDL callback entry, SDL Vulkan extensions/surface, volk/VMA/device creation, and reverse-order cleanup. | Adapt individual SDL/Vulkan sequences after ownership review. The prototype’s `VulkanContext` owns the window, while this architecture’s application does; it uses assertions/`exit`, selects a simple device/queue, and is not a complete robust RHI error model. |
| `src/vk_swapchain.{hpp,cpp}`; `src/vk_renderer.{hpp,cpp}`; `src/vk_sync.{hpp,cpp}` | Acquire/out-of-date/suboptimal handling, per-frame fences/acquire semaphores, per-image render-complete semaphores, dynamic rendering/barriers, resize, submit/present, and cleanup. | Best frame-lifecycle reference. It must be reshaped to empty `SwapchainImage → cancel(cmd) → resize_surface → skip` and present folded into `submit`. Add hidden/zero-size handling and actual pixel-size policy. Audit lifetime order: recreate currently destroys the depth image before its view; hard-coded formats and `vkDeviceWaitIdle` are prototype choices, not RHI policy. |
| `src/vk_mesh.{hpp,cpp}`; `src/vk_shader_data.{hpp,cpp}` | Combined vertex/index VMA buffer, mapped upload, and per-frame shader-data ring. | Reference buffer ownership and frame-ring idea. Current RHI encapsulates staging inside `CopyPass`, uses `uint16` indices for this scene, and defers buffer-device-address; do not copy its BDA-based uniform path or assume mapped memory is device-local/staging-correct. |
| `src/vk_shader.cpp`; `src/vk_pipeline.cpp`; `assets/shader.slang` | Slang-to-SPIR-V module creation and a dynamic-rendering graphics pipeline. | Use only as Vulkan object-mapping reference. It compiles Slang at runtime and links Slang, conflicting with offline blobs/no `libslang`; its bindless/device-address features are explicitly deferred by current RHI v2. The shader’s Sascha Willems copyright and MIT SPDX notice must be retained and followed if that file is reused. |
| `src/vk_textures.{hpp,cpp}`; `src/vk_descriptors.{hpp,cpp}` | KTX mip staging, image transitions, sampler/anisotropy setup, and one variable-count combined-image-sampler binding/pool/set. | Later texture/upload reference only. Textures, KTX, bindless descriptors, and these extra dependencies are outside the unlit first slice; row pitch/format/usage validation still needs an RHI-specific implementation. |
| `src/gltf.{hpp,cpp}` | fastgltf CPU mesh extraction with no Vulkan objects in the parser. | Later `AssetLibrary` reference only. It flattens primitives, ignores scene/node transforms and materials, flips Y for a tutorial convention, converts indices to `uint32`, and supplies no simplified collision meshes. It is not a complete asset layer. |

Build dependencies observed in its CMake include the Vulkan SDK, volk/VMA, runtime Slang, SDL3, GLM, KTX,
and fastgltf. Adding KTX/fastgltf or runtime Slang to Triggle is a separate dependency decision, not part
of this documentation task.

### 6.4 `/home/ngle/workspace/learn_webgpu_sdl3`

| Path (status: external prototype) | Concrete finding | Reuse decision and integration constraints |
| --- | --- | --- |
| `main.cpp` | SDL callbacks; Emscripten canvas surface; asynchronous adapter/device callbacks and not-ready frame skipping; surface capabilities/configuration; current texture view; clear pass; queue submit; browser-present-on-return; explicit WebGPU releases. | Useful initialization/acquire/submit/cleanup checklist for a WebGPU `Device`. It is explicitly fixed-size/non-resizable and contains **no shader, pipeline, mesh, vertex/index buffer, or upload implementation**. Emscripten canvas setup is not native surface setup; verify all callback/API details against the selected Dawn/emdawnwebgpu version. |
| `CMakeLists.txt`; `shell.html` | Emscripten-only C++17 build, `emdawnwebgpu` port flags, SDL3 static port, and `#canvas` shell. | Reference for future browser build wiring only. It is not a native build or proof of the planned C++20/RHI/shader pipeline. |
| `sdl3_strip.md`; `sdl3_strip.patch`; `size_check.sh` | Optional SDL size-reduction experiment and measurement workflow. | Deferred packaging research, not runtime architecture. Do not apply the patch or inherit its upgrade/maintenance burden for the first playable slice. |

## 7. Minimal first runnable vertical slice

The first gate is deliberately smaller than full M2/M3 visual parity:

1. Working pure Board and candidate tests for N=2/N=5, including exact TC-03, deterministic replay with tokens/terminal state, TC-08, `Board(0)`, multi-claim overflow, and near-exhaustion coverage.
2. One SDL3 executable and **one** unlit backend with offline shader artifacts, safe resize/minimize, error logging, and clean shutdown.
3. N=5 board fan, 91 solid-color peg discs (or equivalent simple sprites), placed-band quads, and claimed-triangle markers; all generated without a real asset system.
4. Static Scene/entity transforms from Board anchors, orbit/zoom Camera, and analytic sphere picking clearly labeled as an early backend without final mesh occlusion.
5. Left click-click and left drag through the all-candidates pipeline; unique commit; ambiguous preview/cycle/confirm/cancel; right-drag orbit; wheel zoom; finished-state selection/placement lock.
6. Presenter-side placed-band/marker/feedback synchronization after successful placement only; SDL title/console shows scores, remaining tokens, current turn, `finished`, `winners()` (sole or shared), and candidate instructions. Explicit `R` reset replaces Board, interaction, presentation, and camera deterministically.
7. A playable hot-seat loop with the official 21-token terminal rules and minimal winner/shared-winner title/console text; no rich winner UI and no automatic reset.

### Explicitly deferred

- The second backend and native/browser parity work beyond the selected first target.
- PBR, textures/mips, shadows, post-processing, frame graphs, bindless, and additional passes.
- Real glTF/asset management, authored props, and simplified collision-mesh production.
- Final static mesh blockers and optional Box3D/Jolt/Bullet adapters; no physics simulation is planned merely for picking.
- Runtime animation, articulated assets, and animation-driven collider transforms.
- Retained UI/text framework, rich winner/tie screens, networking, audio, and any non-hot-seat multiplayer.

## 8. Tests and debug gates

There are currently **no repository tests**. Add tests around public contracts rather than making Board
know about presentation.

| Area | Required checks |
| --- | --- |
| Board | TC-01 counts/order; TC-02 placement matrix; all-candidate enumeration; orientation/center; exact TC-03 claims `0,0,1`, owner `0`, scores `[1,0]`, `cur=1`; TC-04 byte-identical `edges/scores/cur/pieces_remaining/finished`; pure `has_scoring_move()` from missing edges without speculative placement. |
| Game over | Default 21 tokens/player and positive constructor argument; TC-08 on `Board(2,1)` ⇒ last-token sole winner `{0}`, zero remaining, finished, later `can_place=false`; `Board(0)` ⇒ finished and shared winners `{0,1}`; deterministic multi-claim overflow; near-exhaustion legal non-scoring moves cannot prolong play and every highest-scoring player wins; `winners()` empty during play. |
| Session/input | Click-click/drag equivalence; zero/unique/multiple candidates; ambiguous confirm and cancel; illegal/empty input has no Board mutation; right-drag never places; finished rejects further selection/placement; only explicit reset clears every transient and terminal state. |
| Picking | TC-07 against every backend: miss, away ray, nearest of many, radius scaling, initial overlap, equal-`t` peg tie; non-normalized rays; fake/mesh blocker nearer ⇒ no peg; no simulation call. |
| Camera | Known center/corner rays with zero-to-one depth, orbit/zoom clamps, resize aspect, and no ray for zero/invalid viewport or non-invertible matrix. |
| Primitive meshes | TC-05 12 vertices/18 indices/normals/AABB; hex fan winding; peg primitive counts; claimed-marker vertices/orientation/winding and no unintended Board mutation. |
| Scene synchronization | One accepted move updates bands, score/tokens/turn exactly once; claims add markers exactly once; last-token/exhaustion updates finished/winner text; rejected/unconfirmed moves change nothing; reset restores baseline; stable IDs survive ordinary moves. |
| RHI smoke/debug | Offline shader/layout checks; `CopyPass` upload → clear → draw board → draw move; `submit` presentation; empty `SwapchainImage` resize/out-of-date/suboptimal/hidden recovery; validation errors; deferred destruction and repeated clean shutdown. Browser checks include `create_device_async` + `tick_fn` swap, zero Asyncify/JSPI, and no separate surface-present call. |

Continue using `board_to_ascii`/`bands_to_ascii` for pure-logic diagnosis and SDL title/console for the first
playable feedback. Optional ray/collider wireframes and GPU labels can be added later as debug-only render
data, not Board responsibilities.
