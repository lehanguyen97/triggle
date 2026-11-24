# Game spec (normative v1)

Conventions: `SHALL` = required for conformance. `TC-` = acceptance test.
All floats are `float32` unless noted. Grid units, Y-up, `sin60 = sin(60°)`.

## 1. Board state

```cpp
// src/core/board.h
struct Vec3 { float x, y, z; };
struct Peg { int q, r; Vec3 pos; };              // axial coords + world pos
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
  std::set<int> usedPegs;
  int numPlayers = 2, cur = 0;
  int scores[4] = {};
};
```

### 1.1 Construction `Board newBoard(int n)`

1. `SHALL` generate pegs for all `(q,r)` with `s=-q-r`, `max(|q|,|r|,|s|) <= n`.
2. World pos `SHALL` be:
   `x = q*0.7 + r*0.35`, `z = r*0.7*sin60`, `y = 0.15`.
3. `SHALL` build `index`, then `computeLines()`, then `computeTriangles()`.

- TC-01: `newBoard(5)` → 91 pegs, 174 lines, 145 tris, deterministic order (q outer, r inner,
  dirs `[(1,0),(0,1),(1,-1)]`).

### 1.2 Queries (pure, no mutation)

- `int pegAt(q,r)`: `SHALL` return index or -1. O(1).
- `const Line* findLine(a,b)`: `SHALL` linear-scan `lines` for a line containing
  both pegs; return first hit or `nullptr`. `SHALL NOT` allocate.
- `bool canPlace(line)`:
  1. `SHALL` return false if all 3 edges already in `edges`.
  2. `SHALL` return true if `bands` empty (first move exempt from adjacency).
  3. Otherwise `SHALL` return true iff any of the 4 pegs ∈ `usedPegs`.
- TC-02: empty board + any valid line → `canPlace==true`. Full duplicate line → false.
  Non-touching second line → false.

### 1.3 Mutation `int placeBand(line)`

Precondition: `canPlace(line)==true` (caller `SHALL` check; `placeBand` asserts in debug).
Postcondition, in order:
1. `bands.push_back(line)`.
2. For `i in 0..2`: `e=makeEdge(pegs[i],pegs[i+1])`; insert iff absent (first placer wins ties).
3. `usedPegs ∪= line.pegs`.
4. `claimed = checkTriangles()`; `scores[cur] += claimed`.
5. `cur = (cur+1) % numPlayers`; return `claimed`.

`checkTriangles() SHALL` scan all tris; unclaimed tri with all 3 edges present
(`makeEdge(p0,p1), (p1,p2), (p0,p2)`) gets `owner=cur`, counted once.

- TC-03: place 3 sides of one unit triangle across 3 moves (2 players) →
  4th completing edge returns `claimed>=1`, `owner` == placer, scores updated.
- TC-04: replay fixed seed game (e.g. first 10 lines) → byte-identical
  `edges/scores/cur`.

## 2. Geometry generation (exact formats)

Vertex format (all meshes, interleaved): `pos(3f) + normal(3f) + color(4f)` = 10 floats
= 40 bytes, little-endian. Index: `uint16` while vertex count < 65536 (always true here).

- Board plane: center + 6 corners from lattice corners
  `(N,0),(0,N),(-N,N),(-N,0),(0,-N),(N,-N)` converted to world; fan indices
  `(0,i+1,i)` for CCW-from-above. `SHALL` be excluded from shadow pass.
- Peg: UV sphere shared mesh, drawn per-peg with translation `model` only.
  Ambient tint per state: default `(0.2,0.2,0.2)`, selected green, hover yellow.
- Band segment P0→P1 (XZ plane): `dir=norm(P1-P0)`, `perp=(-dir.z,0,dir.x)`,
  `halfW=0.015`, `y=0.06` (preview `0.07`); verts `P±perp*halfW`, normal `(0,1,0)`,
  color `playerColor[cur]`; indices per quad `(0,1,2),(2,1,3)` CCW-from-above.
  One band = 3 quads = 12 verts / 18 idx. `SHALL` rebuild whole band mesh on
  `bandDirty` (≤50 bands → ≤600 verts, trivial).
- TC-05: band mesh for 1 placed line → 12 verts, 18 idx, all normals `(0,1,0)`,
  AABB spans the 4 pegs ± halfW.

## 3. Camera / picking / input (behavioral contract)

- Orbit: `yaw/pitch/dist/target` → `viewProj`; wheel = zoom, right-drag = orbit,
  resize event updates aspect. `dist` clamped `[4,25]`.
- `raySphere(o,d,c,2.5*r)` returns nearest `t` or -1 (analytic quadratic, `a>0`).
  `pickPeg` returns closest hit or -1.
- Click-click AND drag `SHALL` converge on `tryPlaceBand(a,b)` =
  `findLine` → `canPlace` → `placeBand` → `bandDirty=true`, clear selection.
  Empty/invalid click `SHALL` clear selection, `SHALL NOT` mutate board.
- TC-06: scripted click pair on known line → band count +1; click on empty → unchanged.

## 4. Out of scope (v1)

Win-screen UI, network/multiplayer beyond hot-seat `cur`, cylinder pegs (keep spheres
until M3), PBR textures (Phong vertex-color only).
