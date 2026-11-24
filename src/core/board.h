#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <map>
#include <set>

// Pure logic, no GPU includes. Board owns the rules; ray math and picking are
// free functions over its public interface (non-member non-friend).
struct Peg { int q, r; glm::vec3 pos; };  // axial coords + world pos
struct Edge {
  int a, b;
  bool operator<(Edge const& o) const { return a < o.a || (a == o.a && b < o.b); }
};
inline Edge make_edge(int a, int b) { return a < b ? Edge{a, b} : Edge{b, a}; }
struct Line { int pegs[4]; };
struct Triangle { int pegs[3]; int owner = -1; };
struct Board {
  std::vector<Peg> pegs;
  std::unordered_map<int64_t, int> index;  // key=(int64)q<<32|r
  std::vector<Line> lines;
  std::vector<Triangle> tris;
  std::vector<Line> bands;
  std::map<Edge, int> edges;
  std::set<int> used_pegs;
  int num_players = 2, cur = 0;
  int scores[4] = {};

  explicit Board(int n);  // builds pegs/index, then lines, then triangles

  int peg_at(int q, int r) const;
  const Line* find_line(int a, int b) const;
  bool can_place(const Line&) const;
  int place_band(const Line&);  // returns newly claimed count; asserts can_place
};

float ray_sphere(const glm::vec3& o, const glm::vec3& d, const glm::vec3& c, float rad);  // -1 miss
int pick_peg(const Board&, const glm::vec3& o, const glm::vec3& d, float radius_scale = 2.5f);
