# Game spec (carried over from `triggle/` — no Go here)

Source of truth: `../triggle-go/game/board.go:1-411`, `../triggle-go/game/game.go:1-200`,
`../triggle-go/ai/design.md`, `../triggle-go/ai/rubber-band-plan.md`, `../triggle-go/ai/gltf-rendering-api.md`.

## 1. Board

Hexagon of pegs on triangular lattice, axial `(q,r)`, `s=-q-r`.
Constraint: `max(|q|,|r|,|s|) <= N`, `N=5` → `3N²+3N+1 = 91` pegs.

World (from `board.go:NewBoard`):
```
x = q*spacing + r*spacing*0.5,  spacing=0.7
z = r*spacing*sin(60°)
y = PegHeight = 0.15
```

Structs:
```cpp
struct Peg { int q, r; Vec3 pos; };
struct Edge { int a, b; };            // sorted a<b, map key
struct Line { int pegs[4]; };         // 4 pegs in order
struct Triangle { int pegs[3]; int owner = -1; };
struct Board {
  std::vector<Peg> pegs;              // 91
  std::unordered_map<Key,int> index;  // (q,r)->peg idx
  std::vector<Line> lines;            // precomputed, ~150
  std::vector<Triangle> tris;         // precomputed up+down unit tris
  std::vector<Line> bands;            // placed
  std::map<Edge,int> edges;           // edge->player
  std::set<int> usedPegs;
  int numPlayers=2, cur=0; int scores[4]={};
};
```

Precompute:
- `computeLines`: dirs `(1,0),(0,1),(1,-1)`, from each peg try +0..+3, keep if all 4 exist.
- `computeTriangles`: up `(q,r),(q+1,r),(q,r+1)`, down `(q+1,r),(q+1,r+1),(q,r+1)`.

## 2. Rules

- Move: 4 pegs in one `Line` (see `FindLine(a,b)`: linear scan `Lines` containing both).
- `CanPlace`: ≥1 new edge (`MakeEdge` not in `edges`); if `bands` non-empty, ≥1 peg in `usedPegs` (adjacency).
- `PlaceBand(line)`: append band, insert 3 edges (skip existing), mark `usedPegs`,
  `claimed=checkTriangles()`, `scores[cur]+=claimed`, `cur=(cur+1)%numPlayers`.
- `checkTriangles`: unclaimed tri with all 3 edges in `edges` → `owner=cur`.
- Win: most triangles when no moves / agreed end (UI TODO in Go version).

## 3. Rendering mapping (what core emits per frame)

Static: board plane (hex fan, wood), border ring (player color), 91 peg instances
(sphere now → cylinder mesh TODO), bands (thin quads, 3 segs/band, 12 verts/band,
`y=0.06`, player color), preview band (yellow, `y=0.07`), owned-tris fill, score pegs.

Per-draw data (see `SceneDrawable` in `triggle/engine/render/types.go:30`):
```
{ mesh, modelMat, program(Phong/Toon), materialId, ambient }
```
Camera: orbit yaw/pitch/dist + target, `viewProj`. Light: dir + `lightVP` ortho + ambient.
Picking: `RaySphere(origin,dir,center,2.5*r)` closest hit; click-click + drag both
converge to `tryPlaceBand(a,b)`.

## 4. Input (ported behavior)

- Right-drag orbit, left click/drag band, wheel zoom, resize event updates aspect.
- Click-click: select A (green) → click B → `FindLine` → `CanPlace` → `PlaceBand`.
- Drag: down on peg A → hover B → live preview mesh (12 verts) + peg tint → up places.
- Empty click / invalid → clear selection (flash later).

## 5. Out of scope (this repo, v1)

No chess moves (viewer + band rules only), no win UI, no cylinders yet (keep spheres
until RHI draws), no glTF PBR — mesh-color Phong first, textures via `gltf-rendering-api.md:Phase-1` later.
