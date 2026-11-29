#include "board.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>

namespace {
[[maybe_unused]] constexpr int MAX_BOARD_RADIUS = 127;
constexpr float PEG_SPACING = 0.7F;
constexpr float PEG_ANCHOR_HEIGHT = 0.15F;
constexpr int BAND_DIRECTIONS[3][2] = {{1, 0}, {0, 1}, {1, -1}};

int64_t peg_key(int q, int r) {
  constexpr int64_t HIGH_WORD = int64_t{1} << 32;
  return static_cast<int64_t>(q) * HIGH_WORD + static_cast<int64_t>(static_cast<uint32_t>(r));
}

bool same_edge(const Edge& left, const Edge& right) {
  return left.a == right.a && left.b == right.b;
}

bool touches_used_pegs(const Board& board, const Line& line) {
  for (int peg : line.pegs) {
    if (board.used_pegs.find(peg) != board.used_pegs.end()) {
      return true;
    }
  }
  return false;
}

bool can_place_ignoring_finished(const Board& board, const Line& line) {
  bool has_missing_edge = false;
  for (int i = 0; i < 3; ++i) {
    const Edge edge = make_edge(line.pegs[i], line.pegs[i + 1]);
    if (board.edges.find(edge) == board.edges.end()) {
      has_missing_edge = true;
      break;
    }
  }
  if (!has_missing_edge) {
    return false;
  }
  if (board.placed_bands.empty()) {
    return true;
  }
  return touches_used_pegs(board, line);
}

bool triangle_uses_edge(const Triangle& triangle, const Edge& edge) {
  return same_edge(make_edge(triangle.pegs[0], triangle.pegs[1]), edge) ||
    same_edge(make_edge(triangle.pegs[1], triangle.pegs[2]), edge) ||
    same_edge(make_edge(triangle.pegs[0], triangle.pegs[2]), edge);
}

int check_triangles(Board& board) {
  const int token_limit = board.pieces_remaining[board.cur];
  int claimed = 0;
  for (Triangle& triangle : board.tris) {
    if (claimed >= token_limit) {
      break;
    }
    if (triangle.owner >= 0) {
      continue;
    }
    const std::array<Edge, 3> triangle_edges = {
      make_edge(triangle.pegs[0], triangle.pegs[1]),
      make_edge(triangle.pegs[1], triangle.pegs[2]),
      make_edge(triangle.pegs[0], triangle.pegs[2]),
    };
    bool complete = true;
    for (const Edge& edge : triangle_edges) {
      if (board.edges.find(edge) == board.edges.end()) {
        complete = false;
        break;
      }
    }
    if (!complete) {
      continue;
    }
    triangle.owner = board.cur;
    ++claimed;
  }
  return claimed;
}
} // namespace

Board::Board(int n, int tokens_per_player) {
  // Caller precondition: 0 <= n <= MAX_BOARD_RADIUS and tokens_per_player > 0.
  // Coordinate intermediates remain int; q/r fit signed 8-bit storage.
  const float sin60 = std::sin(glm::radians(60.0F));
  for (int q = -n; q <= n; ++q) {
    for (int r = -n; r <= n; ++r) {
      const int s = -q - r;
      if (std::max({std::abs(q), std::abs(r), std::abs(s)}) > n) {
        continue;
      }
      const int peg_index = static_cast<int>(pegs.size());
      const glm::vec3 position{
        static_cast<float>(q) * PEG_SPACING + static_cast<float>(r) * PEG_SPACING * 0.5F,
        PEG_ANCHOR_HEIGHT,
        static_cast<float>(r) * PEG_SPACING * sin60,
      };
      pegs.push_back(Peg{q, r, position});
      index.emplace(peg_key(q, r), peg_index);
    }
  }

  for (int q = -n; q <= n; ++q) {
    for (int r = -n; r <= n; ++r) {
      if (peg_at(q, r) < 0) {
        continue;
      }
      for (const auto& direction : BAND_DIRECTIONS) {
        Line line{};
        bool valid = true;
        for (int step = 0; step < 4; ++step) {
          const int peg_index = peg_at(q + step * direction[0], r + step * direction[1]);
          if (peg_index < 0) {
            valid = false;
            break;
          }
          line.pegs[step] = peg_index;
        }
        if (valid) {
          candidate_bands.push_back(line);
        }
      }
    }
  }

  for (int q = -n; q <= n; ++q) {
    for (int r = -n; r <= n; ++r) {
      const int lower_left = peg_at(q, r);
      const int upper_right = peg_at(q + 1, r);
      const int upper_left = peg_at(q, r + 1);
      if (lower_left >= 0 && upper_right >= 0 && upper_left >= 0) {
        tris.push_back(Triangle{{lower_left, upper_right, upper_left}, -1});
      }
      const int lower_right = peg_at(q + 1, r + 1);
      if (upper_right >= 0 && lower_right >= 0 && upper_left >= 0) {
        tris.push_back(Triangle{{upper_right, lower_right, upper_left}, -1});
      }
    }
  }

  for (int& remaining : pieces_remaining) {
    remaining = tokens_per_player;
  }
  finished = !has_scoring_move();
}

int Board::peg_at(int q, int r) const {
  const auto found = index.find(peg_key(q, r));
  return found == index.end() ? -1 : found->second;
}

std::vector<Line> Board::find_lines(int a, int b) const {
  std::vector<Line> matches;
  for (const Line& line : candidate_bands) {
    bool contains_a = false;
    bool contains_b = false;
    for (int peg : line.pegs) {
      contains_a = contains_a || peg == a;
      contains_b = contains_b || peg == b;
    }
    if (contains_a && contains_b) {
      matches.push_back(line);
    }
  }
  return matches;
}

bool Board::can_place(const Line& line) const {
  if (finished) {
    return false;
  }
  return can_place_ignoring_finished(*this, line);
}

int Board::place_band(const Line& line) {
  assert(can_place(line));
  placed_bands.push_back(line);
  for (int i = 0; i < 3; ++i) {
    const Edge edge = make_edge(line.pegs[i], line.pegs[i + 1]);
    edges.emplace(edge, cur);
  }
  for (int peg : line.pegs) {
    used_pegs.insert(peg);
  }

  const int placer = cur;
  const int claimed = check_triangles(*this);
  scores[placer] += claimed;
  pieces_remaining[placer] -= claimed;
  const bool exhausted_tokens = pieces_remaining[placer] == 0;

  cur = (cur + 1) % num_players;
  if (exhausted_tokens) {
    finished = true;
  } else {
    finished = !has_scoring_move();
  }
  return claimed;
}

bool Board::has_scoring_move() const {
  // A legal band advances scoring when it adds an edge of an unclaimed triangle.
  if (finished) {
    return false;
  }
  for (const Line& line : candidate_bands) {
    if (!can_place_ignoring_finished(*this, line)) {
      continue;
    }

    std::array<Edge, 3> missing_edges{};
    int missing_count = 0;
    for (int i = 0; i < 3; ++i) {
      const Edge edge = make_edge(line.pegs[i], line.pegs[i + 1]);
      if (edges.find(edge) == edges.end()) {
        missing_edges[missing_count++] = edge;
      }
    }

    for (int i = 0; i < missing_count; ++i) {
      for (const Triangle& triangle : tris) {
        if (triangle.owner < 0 && triangle_uses_edge(triangle, missing_edges[i])) {
          return true;
        }
      }
    }
  }
  return false;
}

std::vector<int> Board::winners() const {
  if (!finished) {
    return {};
  }
  for (int player = 0; player < num_players; ++player) {
    if (pieces_remaining[player] == 0) {
      return {player};
    }
  }

  int highest_score = std::numeric_limits<int>::min();
  for (int player = 0; player < num_players; ++player) {
    highest_score = std::max(highest_score, scores[player]);
  }
  std::vector<int> winners;
  for (int player = 0; player < num_players; ++player) {
    if (scores[player] == highest_score) {
      winners.push_back(player);
    }
  }
  return winners;
}

glm::vec3 Board::triangle_center(const Triangle& triangle) const {
  return (pegs[triangle.pegs[0]].pos + pegs[triangle.pegs[1]].pos + pegs[triangle.pegs[2]].pos) / 3.0F;
}

TriangleOrientation Board::triangle_orientation(const Triangle& triangle) const {
  const int r_min = std::min({pegs[triangle.pegs[0]].r, pegs[triangle.pegs[1]].r, pegs[triangle.pegs[2]].r});
  int vertices_at_r_min = 0;
  for (int peg : triangle.pegs) {
    if (pegs[peg].r == r_min) {
      ++vertices_at_r_min;
    }
  }
  return vertices_at_r_min == 1 ? TriangleOrientation::Up : TriangleOrientation::Down;
}
