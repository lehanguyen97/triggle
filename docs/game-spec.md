# Game spec

Conventions: `SHALL` = required for conformance. `TC-` = acceptance test.
All floats are `float32` unless noted. Grid units, Y-up, `sin60 = sin(60°)`.

## 1. Board state

```cpp
// src/core/board.h
#include <glm/glm.hpp>                           // glm::vec3, 12B
struct Peg { int q, r; glm::vec3 pos; };         // axial coords + world pos
struct Edge { int a, b; };                       // invariant: a < b
struct Line { int pegs[4]; };                    // ordered along direction
struct Triangle { int pegs[3]; int owner; };     // owner: -1 unclaimed, else player
enum class TriangleOrientation { Down, Up };
struct Board {
  std::vector<Peg> pegs;                         // SHALL have 91 entries for N=5
  std::unordered_map<int64_t,int> index;         // key ((int64)q<<32)|(uint32)r -> peg idx
  std::vector<Line> candidate_bands;              // SHALL have 174 entries for N=5
  std::vector<Triangle> tris;                    // SHALL have 150 entries for N=5
  std::vector<Line> placed_bands;
  std::map<Edge,int> edges;                      // edge -> player id
  std::set<int> used_pegs;
  int num_players = 2, cur = 0;
  int scores[4] = {};
  int pieces_remaining[4] = {21,21,21,21};
  bool finished = false;
};
```

### 1.1 Construction `Board(int n, int tokens_per_player = 21)`

1. `SHALL` generate pegs for all `(q,r)` with `s=-q-r`, `max(|q|,|r|,|s|) <= n`.
2. World pos `SHALL` be:
   `x = q*0.7 + r*0.35`, `z = r*0.7*sin60`, `y = 0.15`.
3. `SHALL` build `index`, then `candidate_bands`, then `tris`.
4. `tokens_per_player` `SHALL` be positive. Initialize every token slot to that value and set
   `finished` exactly when the initial state has no scoring move.

- TC-01: `Board(5)` → 91 pegs, 174 candidate bands, 150 tris, deterministic order (q outer, r inner,
  dirs `[(1,0),(0,1),(1,-1)]`).

### 1.2 Queries (pure, no mutation)

- `int peg_at(q,r)`: `SHALL` return index or -1. O(1).
- `std::vector<Line> find_lines(a,b)`: `SHALL` return every candidate band containing both
  pegs, or an empty vector if none matches. It `SHALL NOT` silently select one candidate.
  This input-time query may allocate. For example, `(0,0)` and `(1,0)` on `Board(2)` belong
  to two candidate bands.
- `glm::vec3 triangle_center(tri)`: `SHALL` return the mean of its three peg positions.
- `TriangleOrientation triangle_orientation(tri)`: for a valid unit triangle, let `r_min`
  be the smallest vertex `r`. Two vertices with `r == r_min` means `Down`; one means `Up`.
  This integer test `SHALL` be independent of vertex order and requires no area calculation.
- `bool has_scoring_move()`: return false if `finished`. Otherwise return true exactly when an
  otherwise-legal candidate band, ignoring the finished-state guard, would complete at least one
  previously unclaimed triangle. Evaluate this from candidate missing edges plus current `edges`;
  do not mutate or speculatively place a band.
- `std::vector<int> winners()`: empty during play. After a last-token victory, return only that
  player. After scoring-move exhaustion, return every active player tied for the highest score.
- `bool can_place(line)`:
  1. `SHALL` return false if `finished`.
  2. `SHALL` return false if all 3 edges already in `edges`.
  3. `SHALL` return true if `placed_bands` empty (first move exempt from adjacency).
  4. Otherwise `SHALL` return true iff any of the 4 pegs ∈ `used_pegs`.
- TC-02: empty board + any valid line → `can_place==true`. Full duplicate line → false.
  Non-touching second line → false.

### 1.3 Mutation `int place_band(line)`

Precondition: `can_place(line)==true` (caller `SHALL` check; `place_band` asserts in debug).
Postcondition, in order:
1. `placed_bands.push_back(line)`.
2. For `i in 0..2`: `e=make_edge(pegs[i],pegs[i+1])`; insert iff absent (first placer wins ties).
3. `used_pegs ∪= line.pegs`.
4. `claimed = check_triangles()`, limited by `pieces_remaining[cur]`.
5. `scores[cur] += claimed`; `pieces_remaining[cur] -= claimed`; record whether this exhausted the
   placer's tokens.
6. `cur = (cur+1) % num_players`.
7. Set `finished` for last-token victory; otherwise set `finished = !has_scoring_move()`.
8. Return `claimed`.

`check_triangles() SHALL` scan `tris` in deterministic Board order. Each unclaimed tri with all 3
edges present (`make_edge(p0,p1), (p1,p2), (p0,p2)`) gets `owner=cur`, counted once. Stop when the
placer has claimed as many triangles as their remaining tokens. If one move completes more triangles
than the placer has tokens, only the earliest triangles in that order are claimed; the others remain
unclaimed because the game ends immediately.

- TC-03: on `Board(2)`, target `{(0,0),(1,0),(0,1)}` and place these bands:
  1. Player 0: `(-2,0),(-1,0),(0,0),(1,0)` → `claimed=0`, scores `[0,0]`, `cur=1`.
  2. Player 1: `(0,-2),(0,-1),(0,0),(0,1)` → `claimed=0`, scores `[0,0]`, `cur=0`.
  3. Player 0: `(-1,2),(0,1),(1,0),(2,-1)` → `claimed=1`, target `owner=0`, scores `[1,0]`, `cur=1`.
- TC-04: replay fixed seed game (e.g. first 10 lines) → byte-identical
  `edges/scores/cur/pieces_remaining/finished`.

### 1.4 Game over

The standard game gives each player 21 tokens. There are exactly two terminal conditions:

1. **Last-token victory:** placing a player's last token ends the game immediately, and that player
   is the sole winner, even if the same band completed additional triangles that could not be claimed.
2. **Scoring-move exhaustion:** after an accepted move, if no otherwise-legal candidate band would
   claim a previously unclaimed triangle, the game ends. Legal non-scoring bands do not prolong play.
   Every active player tied for the highest score is a shared winner.

The no-scoring condition also applies at construction, so a degenerate board with no candidates is
already finished. `finished` rejects all further `can_place`/`place_band` operations; reset is an
explicit new-game action, never automatic. `winners()` is empty during play and never uses current
turn order to break a tie.

- TC-08: run the TC-03 sequence on `Board(2,1)`. The third move places player 0's last token, so
  `finished=true`, `pieces_remaining[0]=0`, and `winners()=={0}`; every later `can_place` is false.
  Separately, `Board(0)` is finished at construction and `winners()=={0,1}` for the default two
  players, demonstrating a shared score tie. A near-exhaustion fixture `SHALL` also verify that legal
  non-scoring candidates cannot prevent the terminal result and that all highest-scoring players win.

## 2. Geometry generation (exact formats)

`Board` `SHALL NOT` generate or own vertices, indices, sprites, meshes, or GPU resources. It supplies peg positions, band and triangle topology, triangle centers, and triangle orientations through its public interface. A separate `BoardMeshBuilder` class `SHALL` consume that information and own any procedural CPU vertex/index generation. The renderer consumes shared or generated meshes plus transforms; mesh generation is not a Board rule operation.

Vertex formats (interleaved, little-endian): `PNC = pos(3f) + normal(3f) + color(4f)` = 10 floats
= 40 bytes (board/peg/band), and `PNUV = pos(3f) + normal(3f) + uv(2f)` = 8 floats
= 32 bytes (textured board/glTF prop). Index: `uint16` while vertex count < 65536 (always true here).
Tangents for normal maps are derived in-shader from `dFdx(uv)` in v1 (no 4th attribute).

- Board plane: center + 6 corners from lattice corners
  `(N,0),(0,N),(-N,N),(-N,0),(0,-N),(N,-N)` converted to world; fan indices
  `(0,i+1,i)` for CCW-from-above. `SHALL` be excluded from shadow pass.
- Peg: UV sphere shared mesh, drawn per-peg with translation `model` only.
  Ambient tint per state: default `(0.2,0.2,0.2)`, selected green, hover yellow.
- Claimed triangle: `BoardMeshBuilder` uses the three Board-supplied vertex positions and
  `triangle_orientation`; it may select a shared up/down mesh or generate the fill geometry.
  `triangle_center` supplies the translation for a mesh centered at its local origin. No
  triangle area calculation is required for placement or orientation.
- Band segment P0→P1 (XZ plane): `dir=norm(P1-P0)`, `perp=(-dir.z,0,dir.x)`,
  `half_w=0.015`, `y=0.06` (preview `0.07`); verts `P±perp*half_w`, normal `(0,1,0)`,
  color `player_color[cur]`; indices per quad `(0,1,2),(2,1,3)` CCW-from-above.
  One band = 3 quads = 12 verts / 18 idx. `SHALL` rebuild whole band mesh on
  `band_dirty` (≤50 bands → ≤600 verts, trivial).
- TC-05: band mesh for 1 placed line → 12 verts, 18 idx, all normals `(0,1,0)`,
  AABB spans the 4 pegs ± half_w.

## 3. Camera / picking / input (behavioral contract)

- Orbit: `yaw/pitch/dist/target` → `view_proj`; wheel = zoom, right-drag = orbit,
  resize event updates aspect. `dist` clamped `[4,25]`.
- Picking `SHALL` use the `PegPicker` interface from `src/core/picking.h`; Board and input code
  `SHALL NOT` depend on a physics-engine world or API.
- `PickRay` contains `origin` and a nonzero `direction`, which need not be normalized. A hit at
  parameter `t` is at `origin + t*direction`. `PickHit{peg=-1,t=-1}` is the miss result.
- `AnalyticPegPicker` is the default backend. Construct it with immutable Board peg positions,
  a positive `peg_radius`, and `radius_scale` (default 2.5). Its static sphere colliders have
  radius `peg_radius*radius_scale`; its analytic quadratic is a private implementation detail.
- Every backend `SHALL` return the nearest nonnegative `t`; use `t=0` when the ray starts inside
  a collider; break equal-`t` ties by the lowest peg index; and leave Board unchanged. Backend
  queries may use internal caches but `SHALL NOT` advance a physics simulation.
- A future `Box3dPegPicker` may adapt the same static colliders to Box3D ray queries. It belongs
  in a separate optional adapter target; no Box3D include or dependency enters `core`.
- TC-07: run the same picking conformance cases against every implemented backend: miss, ray
  pointing away, nearest of multiple hits, radius scaling, initial overlap, and equal-`t` tie.
- Click-click AND drag `SHALL` converge on the same candidate pipeline:
  `find_lines(a,b)` → retain candidates for which `can_place` is true →
  zero candidates: reject without mutation; one candidate: `place_band`; multiple candidates:
  require explicit selection before `place_band`. Only successful placement sets
  `band_dirty=true` and clears the selection.
- Empty/invalid click `SHALL` clear selection, `SHALL NOT` mutate board.
- Once `finished`, input `SHALL NOT` begin a band selection or mutate Board. Presentation `SHALL`
  expose `winners()` through minimal title/console text; only explicit reset starts a new game.
- TC-06: scripted click pair on a unique known line → placed-band count +1; click on empty →
  unchanged; an ambiguous pair → unchanged until the caller explicitly selects a candidate.

## 4. Out of scope (v1)

Rich win-screen UI, band-limited rule variants, network/multiplayer beyond hot-seat `cur`, cylinder pegs (keep spheres
until M3), IBL/HDR/bloom (direct-lit PBR only: base_color sRGB + metallic_roughness/normal linear, no cubemap in v1).
