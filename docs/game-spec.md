# Game spec

Conventions: `SHALL` = required for conformance. `TC-` = acceptance test.
All floats are `float32` unless noted. Grid units, Y-up, `sin60 = sin(60°)`.

## 1. Board state

```cpp
// src/core/board.h
#include <glm/glm.hpp> // glm::vec3, 12B
struct Peg { int q, r; glm::vec3 pos; };              // axial coords + world pos
struct Edge { int a, b; };                       // invariant: a < b
struct Line { int pegs[4]; };                    // ordered along direction
struct Triangle { int pegs[3]; int owner; };     // owner: -1 unclaimed, else player
struct Board {
  std::vector<Peg> pegs;                         // SHALL have 91 entries for N=5
  std::unordered_map<int64_t,int> index;         // key ((int64)q<<32)|(uint32)r -> peg idx
  std::vector<Line> lines;                       // SHALL have 174 entries for N=5
  std::vector<Triangle> tris;                    // SHALL have 145 entries for N=5
  std::vector<Line> bands;
  std::map<Edge,int> edges;                      // edge -> player id
  std::set<int> used_pegs;
  int num_players = 2, cur = 0;
  int scores[4] = {};
};
```

### 1.1 Construction `Board(int n)`

1. `SHALL` generate pegs for all `(q,r)` with `s=-q-r`, `max(|q|,|r|,|s|) <= n`.
2. World pos `SHALL` be:
   `x = q*0.7 + r*0.35`, `z = r*0.7*sin60`, `y = 0.15`.
3. `SHALL` build `index`, then `compute_lines()`, then `compute_triangles()`.

- TC-01: `Board(5)` → 91 pegs, 174 lines, 145 tris, deterministic order (q outer, r inner,
  dirs `[(1,0),(0,1),(1,-1)]`).

### 1.2 Queries (pure, no mutation)

- `int peg_at(q,r)`: `SHALL` return index or -1. O(1).
- `const Line* find_line(a,b)`: `SHALL` linear-scan `lines` for a line containing
  both pegs; return first hit or `nullptr`. `SHALL NOT` allocate.
- `bool can_place(line)`:
  1. `SHALL` return false if all 3 edges already in `edges`.
  2. `SHALL` return true if `bands` empty (first move exempt from adjacency).
  3. Otherwise `SHALL` return true iff any of the 4 pegs ∈ `used_pegs`.
- TC-02: empty board + any valid line → `can_place==true`. Full duplicate line → false.
  Non-touching second line → false.

### 1.3 Mutation `int place_band(line)`

Precondition: `can_place(line)==true` (caller `SHALL` check; `place_band` asserts in debug).
Postcondition, in order:
1. `bands.push_back(line)`.
2. For `i in 0..2`: `e=make_edge(pegs[i],pegs[i+1])`; insert iff absent (first placer wins ties).
3. `used_pegs ∪= line.pegs`.
4. `claimed = check_triangles()`; `scores[cur] += claimed`.
5. `cur = (cur+1) % num_players`; return `claimed`.

`check_triangles() SHALL` scan all tris; unclaimed tri with all 3 edges present
(`make_edge(p0,p1), (p1,p2), (p0,p2)`) gets `owner=cur`, counted once.

- TC-03: place 3 sides of one unit triangle across 3 moves (2 players) →
  4th completing edge returns `claimed>=1`, `owner` == placer, scores updated.
- TC-04: replay fixed seed game (e.g. first 10 lines) → byte-identical
  `edges/scores/cur`.

## 2. Geometry generation (exact formats)

Vertex formats (interleaved, little-endian): `PNC = pos(3f) + normal(3f) + color(4f)` = 10 floats
= 40 bytes (board/peg/band), and `PNUV = pos(3f) + normal(3f) + uv(2f)` = 8 floats
= 32 bytes (textured board/glTF prop). Index: `uint16` while vertex count < 65536 (always true here).
Tangents for normal maps are derived in-shader from `dFdx(uv)` in v1 (no 4th attribute).

- Board plane: center + 6 corners from lattice corners
  `(N,0),(0,N),(-N,N),(-N,0),(0,-N),(N,-N)` converted to world; fan indices
  `(0,i+1,i)` for CCW-from-above. `SHALL` be excluded from shadow pass.
- Peg: UV sphere shared mesh, drawn per-peg with translation `model` only.
  Ambient tint per state: default `(0.2,0.2,0.2)`, selected green, hover yellow.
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
- `ray_sphere(o,d,c,2.5*r)` returns nearest `t` or -1 (analytic quadratic, `a>0`).
  `pick_peg` returns closest hit or -1.
- Click-click AND drag `SHALL` converge on `try_place_band(a,b)` =
  `find_line` → `can_place` → `place_band` → `band_dirty=true`, clear selection.
  Empty/invalid click `SHALL` clear selection, `SHALL NOT` mutate board.
- TC-06: scripted click pair on known line → band count +1; click on empty → unchanged.

## 4. Out of scope (v1)

Win-screen UI, network/multiplayer beyond hot-seat `cur`, cylinder pegs (keep spheres
until M3), IBL/HDR/bloom (direct-lit PBR only: base_color sRGB + metallic_roughness/normal linear, no cubemap in v1).
