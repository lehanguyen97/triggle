#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <map>
#include <set>

// Pure logic, no GPU or physics includes. Board owns rules and layout; picking
// is behind the PegPicker interface in picking.h.
struct Peg { int q, r; glm::vec3 pos; };  // axial coords + world pos
struct Edge {
  int a, b;
  bool operator<(Edge const& o) const { return a < o.a || (a == o.a && b < o.b); }
};
inline Edge make_edge(int a, int b) { return a < b ? Edge{a, b} : Edge{b, a}; }
struct Line { int pegs[4]; };
struct Triangle { int pegs[3]; int owner = -1; };
enum class TriangleOrientation { Down, Up };
struct Board {
  std::vector<Peg> pegs;
  std::unordered_map<int64_t, int> index;  // key=(int64)q<<32|r
  std::vector<Line> candidate_bands;
  std::vector<Triangle> tris;
  std::vector<Line> placed_bands;
  std::map<Edge, int> edges;
  std::set<int> used_pegs;
  int num_players = 2, cur = 0;
  int scores[4] = {};
  int pieces_remaining[4] = {21, 21, 21, 21};
  bool finished = false;

  // Builds pegs/index, then candidate bands, then triangles and terminal state.
  explicit Board(int n, int tokens_per_player = 21);

  int peg_at(int q, int r) const;
  std::vector<Line> find_lines(int a, int b) const;  // every candidate containing both pegs
  bool can_place(const Line&) const;
  int place_band(const Line&);  // returns newly claimed count; asserts can_place
  bool has_scoring_move() const;
  std::vector<int> winners() const;  // empty during play; includes shared winners on a tie

  glm::vec3 triangle_center(const Triangle&) const;  // mean of the three peg positions
  TriangleOrientation triangle_orientation(const Triangle&) const;  // vertex-order independent
};
