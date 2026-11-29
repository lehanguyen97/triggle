#include <gtest/gtest.h>

#include "board.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <type_traits>
#include <vector>

namespace {
struct AxialCoord {
  int q;
  int r;
};

void check_near(float actual, float expected, float tolerance = 1.0e-5F) {
  EXPECT_NEAR(actual, expected, tolerance);
}

void check_vec_near(const glm::vec3& actual, const glm::vec3& expected, float tolerance = 1.0e-5F) {
  EXPECT_NEAR(glm::length(actual - expected), 0.0F, tolerance);
}

bool same_line(const Line& left, const Line& right) {
  for (int i = 0; i < 4; ++i) {
    if (left.pegs[i] != right.pegs[i]) {
      return false;
    }
  }
  return true;
}

bool line_contains_peg(const Line& line, int peg) {
  return std::find(std::begin(line.pegs), std::end(line.pegs), peg) != std::end(line.pegs);
}

bool same_edge_local(const Edge& left, const Edge& right) {
  return left.a == right.a && left.b == right.b;
}

bool line_has_edge(const Line& line, int a, int b) {
  const Edge wanted = make_edge(a, b);
  for (int i = 0; i < 3; ++i) {
    if (same_edge_local(make_edge(line.pegs[i], line.pegs[i + 1]), wanted)) {
      return true;
    }
  }
  return false;
}

bool all_edges_present(const Board& board, const Line& line) {
  for (int i = 0; i < 3; ++i) {
    if (board.edges.find(make_edge(line.pegs[i], line.pegs[i + 1])) == board.edges.end()) {
      return false;
    }
  }
  return true;
}

Line line_from_coords(const Board& board, const std::array<AxialCoord, 4>& coords) {
  Line line{};
  for (int i = 0; i < 4; ++i) {
    line.pegs[i] = board.peg_at(coords[i].q, coords[i].r);
    if (line.pegs[i] < 0) {
      ADD_FAILURE() << "Missing peg at axial coordinates (" << coords[i].q << ", " << coords[i].r << ')';
      return {};
    }
  }
  return line;
}

Triangle triangle_from_coords(const Board& board, const std::array<AxialCoord, 3>& coords) {
  Triangle triangle{};
  for (int i = 0; i < 3; ++i) {
    triangle.pegs[i] = board.peg_at(coords[i].q, coords[i].r);
    if (triangle.pegs[i] < 0) {
      ADD_FAILURE() << "Missing peg at axial coordinates (" << coords[i].q << ", " << coords[i].r << ')';
      return {};
    }
  }
  return triangle;
}

int triangle_index(const Board& board, const std::array<AxialCoord, 3>& coords) {
  for (int i = 0; i < static_cast<int>(board.tris.size()); ++i) {
    bool matches = true;
    for (const AxialCoord& coord : coords) {
      bool found = false;
      for (int peg_index : board.tris[i].pegs) {
        const Peg& peg = board.pegs[peg_index];
        found = found || (peg.q == coord.q && peg.r == coord.r);
      }
      if (!found) {
        matches = false;
        break;
      }
    }
    if (matches) {
      return i;
    }
  }
  ADD_FAILURE() << "Triangle not found for requested axial coordinates";
  return -1;
}

int band_index_with_edge(const Board& board, int a, int b) {
  for (int i = 0; i < static_cast<int>(board.candidate_bands.size()); ++i) {
    if (line_has_edge(board.candidate_bands[i], a, b)) {
      return i;
    }
  }
  ADD_FAILURE() << "Candidate band not found for requested edge";
  return -1;
}

template <typename T> void append_pod(std::vector<std::byte>& bytes, const T& value) {
  static_assert(std::is_trivially_copyable_v<T>);
  const auto* source = reinterpret_cast<const std::byte*>(&value);
  bytes.insert(bytes.end(), source, source + sizeof(T));
}

std::vector<std::byte> board_state_bytes(const Board& board) {
  std::vector<std::byte> bytes;
  for (const auto& [edge, owner] : board.edges) {
    append_pod(bytes, edge.a);
    append_pod(bytes, edge.b);
    append_pod(bytes, owner);
  }
  for (int score : board.scores) {
    append_pod(bytes, score);
  }
  append_pod(bytes, board.cur);
  for (int remaining : board.pieces_remaining) {
    append_pod(bytes, remaining);
  }
  append_pod(bytes, static_cast<std::uint8_t>(board.finished));
  for (const Line& line : board.placed_bands) {
    for (int peg : line.pegs) {
      append_pod(bytes, peg);
    }
  }
  for (const Triangle& triangle : board.tris) {
    for (int peg : triangle.pegs) {
      append_pod(bytes, peg);
    }
    append_pod(bytes, triangle.owner);
  }
  for (int peg : board.used_pegs) {
    append_pod(bytes, peg);
  }
  return bytes;
}

std::array<Line, 3> tc03_lines(const Board& board) {
  return {
    line_from_coords(board, {{{-2, 0}, {-1, 0}, {0, 0}, {1, 0}}}),
    line_from_coords(board, {{{0, -2}, {0, -1}, {0, 0}, {0, 1}}}),
    line_from_coords(board, {{{-1, 2}, {0, 1}, {1, 0}, {2, -1}}}),
  };
}

Board near_exhaustion_fixture() {
  Board board(2, 25);
  const int a = board.peg_at(0, 0);
  const int b = board.peg_at(1, 0);
  const int c = board.peg_at(0, 1);
  const int target_index = triangle_index(board, {{{0, 0}, {1, 0}, {0, 1}}});
  int already_claimed = 0;
  for (int i = 0; i < static_cast<int>(board.tris.size()); ++i) {
    if (i == target_index) {
      continue;
    }
    const int owner = already_claimed < 11 ? 0 : 1;
    board.tris[i].owner = owner;
    ++board.scores[owner];
    ++already_claimed;
  }
  EXPECT_EQ(already_claimed, 23);
  board.pieces_remaining[0] = 25 - board.scores[0];
  board.pieces_remaining[1] = 25 - board.scores[1];
  board.edges.emplace(make_edge(a, b), 1);
  board.edges.emplace(make_edge(a, c), 1);
  const int first_band_index = band_index_with_edge(board, a, b);
  if (first_band_index < 0) {
    return board;
  }
  const int second_band_index = band_index_with_edge(board, a, c);
  if (second_band_index < 0) {
    return board;
  }
  const Line first_band = board.candidate_bands[first_band_index];
  const Line second_band = board.candidate_bands[second_band_index];
  board.placed_bands.push_back(first_band);
  board.placed_bands.push_back(second_band);
  for (const Line& line : board.placed_bands) {
    board.used_pegs.insert(std::begin(line.pegs), std::end(line.pegs));
  }
  return board;
}

Board multi_claim_fixture() {
  Board board(2, 1);
  const int a = board.peg_at(0, 0);
  const int b = board.peg_at(1, 0);
  const int c = board.peg_at(0, 1);
  const int d = board.peg_at(1, -1);
  board.edges.emplace(make_edge(a, c), 1);
  board.edges.emplace(make_edge(b, c), 1);
  board.edges.emplace(make_edge(a, d), 1);
  board.edges.emplace(make_edge(b, d), 1);
  const int first_band_index = band_index_with_edge(board, a, c);
  if (first_band_index < 0) {
    return board;
  }
  const int second_band_index = band_index_with_edge(board, a, d);
  if (second_band_index < 0) {
    return board;
  }
  const Line first_band = board.candidate_bands[first_band_index];
  const Line second_band = board.candidate_bands[second_band_index];
  board.placed_bands.push_back(first_band);
  board.placed_bands.push_back(second_band);
  for (const Line& line : board.placed_bands) {
    board.used_pegs.insert(std::begin(line.pegs), std::end(line.pegs));
  }
  return board;
}
} // namespace

TEST(board_test, tc01_topology_and_order) {
  Board board(5);
  EXPECT_EQ(board.pegs.size(), 91);
  EXPECT_EQ(board.candidate_bands.size(), 174);
  EXPECT_EQ(board.tris.size(), 150);

  const float sin60 = std::sin(glm::radians(60.0F));
  int expected_peg = 0;
  for (int q = -5; q <= 5; ++q) {
    for (int r = -5; r <= 5; ++r) {
      const int s = -q - r;
      if (std::max({std::abs(q), std::abs(r), std::abs(s)}) > 5) {
        continue;
      }
      ASSERT_LT(expected_peg, static_cast<int>(board.pegs.size()));
      const Peg& peg = board.pegs[expected_peg];
      EXPECT_EQ(peg.q, q);
      EXPECT_EQ(peg.r, r);
      check_near(peg.pos.x, static_cast<float>(q) * 0.7F + static_cast<float>(r) * 0.35F);
      check_near(peg.pos.y, 0.15F);
      check_near(peg.pos.z, static_cast<float>(r) * 0.7F * sin60);
      EXPECT_EQ(board.peg_at(q, r), expected_peg);
      ++expected_peg;
    }
  }
  EXPECT_EQ(expected_peg, 91);
  EXPECT_EQ(board.peg_at(6, 0), -1);
  EXPECT_EQ(board.peg_at(0, 6), -1);

  constexpr int DIRECTIONS[3][2] = {{1, 0}, {0, 1}, {1, -1}};
  int expected_band = 0;
  for (int q = -5; q <= 5; ++q) {
    for (int r = -5; r <= 5; ++r) {
      for (const auto& direction : DIRECTIONS) {
        std::array<int, 4> expected_pegs{};
        bool valid = true;
        for (int step = 0; step < 4; ++step) {
          expected_pegs[step] = board.peg_at(q + step * direction[0], r + step * direction[1]);
          if (expected_pegs[step] < 0) {
            valid = false;
            break;
          }
        }
        if (!valid) {
          continue;
        }
        ASSERT_LT(expected_band, static_cast<int>(board.candidate_bands.size()));
        for (int step = 0; step < 4; ++step) {
          EXPECT_EQ(board.candidate_bands[expected_band].pegs[step], expected_pegs[step]);
        }
        ++expected_band;
      }
    }
  }
  EXPECT_EQ(expected_band, 174);

  int expected_triangle = 0;
  for (int q = -5; q <= 5; ++q) {
    for (int r = -5; r <= 5; ++r) {
      const std::array<std::array<AxialCoord, 3>, 2> coords = {{
        {{{q, r}, {q + 1, r}, {q, r + 1}}},
        {{{q + 1, r}, {q + 1, r + 1}, {q, r + 1}}},
      }};
      for (const auto& triangle_coords : coords) {
        bool valid = true;
        for (const AxialCoord& coord : triangle_coords) {
          valid = valid && board.peg_at(coord.q, coord.r) >= 0;
        }
        if (!valid) {
          continue;
        }
        ASSERT_LT(expected_triangle, static_cast<int>(board.tris.size()));
        const Triangle& triangle = board.tris[expected_triangle];
        for (int vertex = 0; vertex < 3; ++vertex) {
          ASSERT_GE(triangle.pegs[vertex], 0);
          ASSERT_LT(triangle.pegs[vertex], static_cast<int>(board.pegs.size()));
          const Peg& peg = board.pegs[triangle.pegs[vertex]];
          EXPECT_EQ(peg.q, triangle_coords[vertex].q);
          EXPECT_EQ(peg.r, triangle_coords[vertex].r);
        }
        EXPECT_EQ(triangle.owner, -1);
        ++expected_triangle;
      }
    }
  }
  EXPECT_EQ(expected_triangle, 150);
}

TEST(board_test, tc02_placement_matrix) {
  Board board(2);
  const Line first = board.candidate_bands.front();
  EXPECT_TRUE(board.can_place(first));
  EXPECT_EQ(board.place_band(first), 0);
  EXPECT_FALSE(board.can_place(first));

  bool found_non_touching = false;
  bool found_touching_with_new_edge = false;
  for (const Line& line : board.candidate_bands) {
    if (same_line(line, first)) {
      continue;
    }
    const bool touching = std::any_of(std::begin(line.pegs), std::end(line.pegs),
      [&](int peg) { return board.used_pegs.find(peg) != board.used_pegs.end(); });
    if (!touching) {
      EXPECT_FALSE(board.can_place(line));
      found_non_touching = true;
    } else if (!all_edges_present(board, line)) {
      EXPECT_TRUE(board.can_place(line));
      found_touching_with_new_edge = true;
    }
  }
  EXPECT_TRUE(found_non_touching);
  EXPECT_TRUE(found_touching_with_new_edge);

  Board edge_guard(2);
  for (int i = 0; i < 3; ++i) {
    edge_guard.edges.emplace(make_edge(first.pegs[i], first.pegs[i + 1]), 0);
  }
  EXPECT_FALSE(edge_guard.can_place(first));

  Board finished_guard(2);
  finished_guard.finished = true;
  EXPECT_FALSE(finished_guard.can_place(finished_guard.candidate_bands.front()));
}

TEST(board_test, all_candidate_enumeration) {
  Board board(2);
  const int a = board.peg_at(0, 0);
  const int b = board.peg_at(1, 0);
  const std::vector<Line> matches = board.find_lines(a, b);
  EXPECT_EQ(matches.size(), 2);

  std::vector<Line> expected;
  for (const Line& line : board.candidate_bands) {
    if (line_contains_peg(line, a) && line_contains_peg(line, b)) {
      expected.push_back(line);
    }
  }
  ASSERT_EQ(matches.size(), expected.size());
  for (int i = 0; i < static_cast<int>(matches.size()); ++i) {
    EXPECT_TRUE(same_line(matches[i], expected[i]));
  }
  EXPECT_TRUE(board.find_lines(-1, b).empty());
  EXPECT_TRUE(board.find_lines(a, board.pegs.size()).empty());
}

TEST(board_test, triangle_queries) {
  Board board(2);
  const Triangle two_at_r_min = triangle_from_coords(board, {{{0, 0}, {1, 0}, {0, 1}}});
  const Triangle one_at_r_min = triangle_from_coords(board, {{{1, 0}, {1, 1}, {0, 1}}});
  const glm::vec3 down_center = (board.pegs[two_at_r_min.pegs[0]].pos + board.pegs[two_at_r_min.pegs[1]].pos +
                                  board.pegs[two_at_r_min.pegs[2]].pos) /
    3.0F;
  const glm::vec3 up_center = (board.pegs[one_at_r_min.pegs[0]].pos + board.pegs[one_at_r_min.pegs[1]].pos +
                                board.pegs[one_at_r_min.pegs[2]].pos) /
    3.0F;
  check_vec_near(board.triangle_center(two_at_r_min), down_center);
  check_vec_near(board.triangle_center(one_at_r_min), up_center);
  EXPECT_EQ(board.triangle_orientation(two_at_r_min), TriangleOrientation::Down);
  EXPECT_EQ(board.triangle_orientation(one_at_r_min), TriangleOrientation::Up);

  std::array<int, 3> order{0, 1, 2};
  do {
    Triangle reordered{};
    for (int i = 0; i < 3; ++i) {
      reordered.pegs[i] = two_at_r_min.pegs[order[i]];
    }
    EXPECT_EQ(board.triangle_orientation(reordered), TriangleOrientation::Down);
    check_vec_near(board.triangle_center(reordered), down_center);
  } while (std::next_permutation(order.begin(), order.end()));

  order = {0, 1, 2};
  do {
    Triangle reordered{};
    for (int i = 0; i < 3; ++i) {
      reordered.pegs[i] = one_at_r_min.pegs[order[i]];
    }
    EXPECT_EQ(board.triangle_orientation(reordered), TriangleOrientation::Up);
    check_vec_near(board.triangle_center(reordered), up_center);
  } while (std::next_permutation(order.begin(), order.end()));
}

TEST(board_test, tc03_claim_score_turn) {
  Board board(2);
  const std::array<Line, 3> lines = tc03_lines(board);
  EXPECT_TRUE(board.can_place(lines[0]));
  EXPECT_EQ(board.place_band(lines[0]), 0);
  EXPECT_EQ(board.scores[0], 0);
  EXPECT_EQ(board.scores[1], 0);
  EXPECT_EQ(board.cur, 1);
  EXPECT_TRUE(board.winners().empty());

  EXPECT_TRUE(board.can_place(lines[1]));
  EXPECT_EQ(board.place_band(lines[1]), 0);
  EXPECT_EQ(board.scores[0], 0);
  EXPECT_EQ(board.scores[1], 0);
  EXPECT_EQ(board.cur, 0);
  EXPECT_TRUE(board.winners().empty());

  EXPECT_TRUE(board.can_place(lines[2]));
  EXPECT_EQ(board.place_band(lines[2]), 1);
  const int target = triangle_index(board, {{{0, 0}, {1, 0}, {0, 1}}});
  ASSERT_GE(target, 0);
  EXPECT_EQ(board.tris[target].owner, 0);
  EXPECT_EQ(board.scores[0], 1);
  EXPECT_EQ(board.scores[1], 0);
  EXPECT_EQ(board.cur, 1);
  EXPECT_FALSE(board.finished);
  EXPECT_TRUE(board.winners().empty());
  EXPECT_EQ(board.pieces_remaining[0], 20);
  for (int player = 1; player < 4; ++player) {
    EXPECT_EQ(board.pieces_remaining[player], 21);
  }
}

TEST(board_test, tc04_replay_determinism) {
  Board left(5);
  Board right(5);
  for (int move = 0; move < 10; ++move) {
    int left_accepted = 0;
    for (const Line& line : left.candidate_bands) {
      if (left.can_place(line)) {
        left.place_band(line);
        left_accepted = 1;
        break;
      }
    }
    int right_accepted = 0;
    for (const Line& line : right.candidate_bands) {
      if (right.can_place(line)) {
        right.place_band(line);
        right_accepted = 1;
        break;
      }
    }
    EXPECT_EQ(left_accepted, 1);
    EXPECT_EQ(right_accepted, 1);
    EXPECT_EQ(board_state_bytes(left), board_state_bytes(right));
  }
  EXPECT_EQ(left.placed_bands.size(), 10);
  EXPECT_EQ(right.placed_bands.size(), 10);
}

TEST(board_test, tc08_terminal_rules) {
  Board board(2, 1);
  const std::array<Line, 3> lines = tc03_lines(board);
  EXPECT_EQ(board.place_band(lines[0]), 0);
  EXPECT_FALSE(board.finished);
  EXPECT_TRUE(board.winners().empty());
  EXPECT_EQ(board.place_band(lines[1]), 0);
  EXPECT_FALSE(board.finished);
  EXPECT_TRUE(board.winners().empty());
  EXPECT_EQ(board.place_band(lines[2]), 1);
  EXPECT_TRUE(board.finished);
  EXPECT_EQ(board.pieces_remaining[0], 0);
  EXPECT_EQ(board.pieces_remaining[1], 1);
  EXPECT_EQ(board.cur, 1);
  EXPECT_EQ(board.winners(), std::vector<int>{0});
  for (const Line& line : board.candidate_bands) {
    EXPECT_FALSE(board.can_place(line));
  }

  Board last_token_precedence(2, 1);
  const std::array<Line, 3> precedence_lines = tc03_lines(last_token_precedence);
  last_token_precedence.place_band(precedence_lines[0]);
  last_token_precedence.place_band(precedence_lines[1]);
  last_token_precedence.scores[1] = 5;
  EXPECT_EQ(last_token_precedence.place_band(precedence_lines[2]), 1);
  EXPECT_TRUE(last_token_precedence.finished);
  EXPECT_EQ(last_token_precedence.pieces_remaining[0], 0);
  EXPECT_EQ(last_token_precedence.winners(), std::vector<int>{0});

  Board degenerate(0);
  EXPECT_TRUE(degenerate.finished);
  EXPECT_EQ(degenerate.winners(), std::vector<int>({0, 1}));
  EXPECT_EQ(degenerate.pegs.size(), 1);
  EXPECT_TRUE(degenerate.candidate_bands.empty());
  EXPECT_TRUE(degenerate.tris.empty());

  Board radius_one(1);
  EXPECT_TRUE(radius_one.finished);
  EXPECT_TRUE(radius_one.candidate_bands.empty());
}

TEST(board_test, near_exhaustion_shared_winners) {
  Board board = near_exhaustion_fixture();
  const Line finishing_band = line_from_coords(board, {{{-1, 2}, {0, 1}, {1, 0}, {2, -1}}});
  EXPECT_TRUE(board.has_scoring_move());
  EXPECT_TRUE(board.can_place(finishing_band));
  bool found_legal_non_scoring_alternative = false;
  for (const Line& line : board.candidate_bands) {
    if (!same_line(line, finishing_band) && board.can_place(line)) {
      found_legal_non_scoring_alternative = true;
      break;
    }
  }
  EXPECT_TRUE(found_legal_non_scoring_alternative);
  EXPECT_EQ(board.place_band(finishing_band), 1);
  EXPECT_EQ(board.scores[0], 12);
  EXPECT_EQ(board.scores[1], 12);
  EXPECT_EQ(board.pieces_remaining[0], 13);
  EXPECT_EQ(board.pieces_remaining[1], 13);
  EXPECT_EQ(board.cur, 1);
  EXPECT_TRUE(board.finished);
  EXPECT_EQ(board.winners(), std::vector<int>({0, 1}));
  for (const Line& line : board.candidate_bands) {
    EXPECT_FALSE(board.can_place(line));
  }

  Board continuation = board;
  continuation.finished = false;
  bool found_legal_non_scoring_band = false;
  for (const Line& line : continuation.candidate_bands) {
    if (continuation.can_place(line)) {
      found_legal_non_scoring_band = true;
      break;
    }
  }
  EXPECT_TRUE(found_legal_non_scoring_band);
  const std::vector<std::byte> before_query = board_state_bytes(continuation);
  EXPECT_FALSE(continuation.has_scoring_move());
  EXPECT_EQ(board_state_bytes(continuation), before_query);
  EXPECT_TRUE(continuation.winners().empty());

  Board non_tied = near_exhaustion_fixture();
  bool transferred_score = false;
  for (Triangle& triangle : non_tied.tris) {
    if (triangle.owner == 0) {
      triangle.owner = 1;
      --non_tied.scores[0];
      ++non_tied.scores[1];
      ++non_tied.pieces_remaining[0];
      --non_tied.pieces_remaining[1];
      transferred_score = true;
      break;
    }
  }
  EXPECT_TRUE(transferred_score);
  EXPECT_EQ(non_tied.place_band(finishing_band), 1);
  EXPECT_TRUE(non_tied.finished);
  EXPECT_EQ(non_tied.scores[0], 11);
  EXPECT_EQ(non_tied.scores[1], 13);
  EXPECT_EQ(non_tied.winners(), std::vector<int>{1});
}

TEST(board_test, multi_claim_overflow) {
  Board board = multi_claim_fixture();
  const Line finishing_band = line_from_coords(board, {{{-2, 0}, {-1, 0}, {0, 0}, {1, 0}}});
  const int two_at_r_min_index = triangle_index(board, {{{0, 0}, {1, 0}, {0, 1}}});
  const int one_at_r_min_index = triangle_index(board, {{{0, 0}, {1, 0}, {1, -1}}});
  ASSERT_GE(two_at_r_min_index, 0);
  ASSERT_GE(one_at_r_min_index, 0);
  EXPECT_LT(one_at_r_min_index, two_at_r_min_index);
  EXPECT_EQ(board.tris[two_at_r_min_index].owner, -1);
  EXPECT_EQ(board.tris[one_at_r_min_index].owner, -1);
  EXPECT_TRUE(board.can_place(finishing_band));
  EXPECT_EQ(board.place_band(finishing_band), 1);
  EXPECT_TRUE(board.finished);
  EXPECT_EQ(board.pieces_remaining[0], 0);
  EXPECT_EQ(board.scores[0], 1);
  EXPECT_EQ(board.cur, 1);
  EXPECT_EQ(board.winners(), std::vector<int>{0});
  EXPECT_EQ(board.tris[one_at_r_min_index].owner, 0);
  EXPECT_EQ(board.tris[two_at_r_min_index].owner, -1);
  int claimed_triangles = 0;
  for (const Triangle& triangle : board.tris) {
    if (triangle.owner == 0) {
      ++claimed_triangles;
    }
  }
  EXPECT_EQ(claimed_triangles, 1);

  Board replay = multi_claim_fixture();
  EXPECT_EQ(replay.place_band(finishing_band), 1);
  EXPECT_EQ(board_state_bytes(board), board_state_bytes(replay));
}

TEST(board_test, has_scoring_move_purity) {
  Board initial(2);
  const std::vector<std::byte> initial_before = board_state_bytes(initial);
  EXPECT_FALSE(initial.finished);
  EXPECT_TRUE(initial.has_scoring_move());
  EXPECT_EQ(board_state_bytes(initial), initial_before);

  Board board(2);
  const std::array<Line, 3> lines = tc03_lines(board);
  board.place_band(lines[0]);
  board.place_band(lines[1]);
  const std::vector<std::byte> before_query = board_state_bytes(board);
  EXPECT_TRUE(board.has_scoring_move());
  EXPECT_TRUE(board.has_scoring_move());
  EXPECT_EQ(board_state_bytes(board), before_query);

  Board finished = board;
  finished.finished = true;
  const std::vector<std::byte> finished_before = board_state_bytes(finished);
  EXPECT_FALSE(finished.has_scoring_move());
  EXPECT_EQ(board_state_bytes(finished), finished_before);

  Board exhausted = near_exhaustion_fixture();
  exhausted.place_band(line_from_coords(exhausted, {{{-1, 2}, {0, 1}, {1, 0}, {2, -1}}}));
  exhausted.finished = false;
  const std::vector<std::byte> exhausted_before = board_state_bytes(exhausted);
  EXPECT_FALSE(exhausted.has_scoring_move());
  EXPECT_EQ(board_state_bytes(exhausted), exhausted_before);

  Board illegal(2);
  const int a = illegal.peg_at(0, 0);
  const int b = illegal.peg_at(1, 0);
  const int c = illegal.peg_at(0, 1);
  illegal.edges.emplace(make_edge(a, b), 0);
  illegal.edges.emplace(make_edge(a, c), 0);
  illegal.placed_bands.push_back(illegal.candidate_bands.front());
  illegal.used_pegs.clear();
  EXPECT_FALSE(illegal.has_scoring_move());
}

TEST(board_test, positive_constructor_arguments) {
  Board defaults(5);
  EXPECT_EQ(defaults.num_players, 2);
  EXPECT_EQ(defaults.cur, 0);
  EXPECT_FALSE(defaults.finished);
  for (int score : defaults.scores) {
    EXPECT_EQ(score, 0);
  }
  for (int remaining : defaults.pieces_remaining) {
    EXPECT_EQ(remaining, 21);
  }

  Board custom(2, 3);
  for (int remaining : custom.pieces_remaining) {
    EXPECT_EQ(remaining, 3);
  }
  EXPECT_FALSE(custom.finished);

  Board minimum_radius(0, 1);
  EXPECT_TRUE(minimum_radius.finished);
  EXPECT_EQ(minimum_radius.winners(), std::vector<int>({0, 1}));
}

TEST(board_test, maximum_supported_radius) {
  constexpr int MAX_RADIUS = 127;
  Board board(MAX_RADIUS);
  EXPECT_EQ(board.pegs.size(), 48769);
  EXPECT_EQ(board.candidate_bands.size(), 144012);
  EXPECT_EQ(board.tris.size(), 96774);
  EXPECT_GE(board.peg_at(-MAX_RADIUS, 0), 0);
  EXPECT_GE(board.peg_at(MAX_RADIUS, 0), 0);
  EXPECT_GE(board.peg_at(0, -MAX_RADIUS), 0);
  EXPECT_GE(board.peg_at(0, MAX_RADIUS), 0);
  EXPECT_GE(board.peg_at(-MAX_RADIUS, MAX_RADIUS), 0);
  EXPECT_GE(board.peg_at(MAX_RADIUS, -MAX_RADIUS), 0);
  EXPECT_EQ(board.peg_at(MAX_RADIUS + 1, 0), -1);
  EXPECT_EQ(board.peg_at(0, MAX_RADIUS + 1), -1);
  const int center_peg = board.peg_at(0, 0);
  ASSERT_GE(center_peg, 0);
  EXPECT_EQ(board.pegs[center_peg].pos.y, 0.15F);
  EXPECT_FALSE(board.finished);
  EXPECT_TRUE(board.has_scoring_move());
}

TEST(board_test, first_placer_edge_ownership) {
  Board board(2);
  const Line first = line_from_coords(board, {{{-2, 0}, {-1, 0}, {0, 0}, {1, 0}}});
  const Line second = line_from_coords(board, {{{-1, 0}, {0, 0}, {1, 0}, {2, 0}}});
  EXPECT_EQ(board.place_band(first), 0);
  EXPECT_TRUE(board.can_place(second));
  EXPECT_EQ(board.place_band(second), 0);
  EXPECT_EQ(board.edges.at(make_edge(board.peg_at(-1, 0), board.peg_at(0, 0))), 0);
  EXPECT_EQ(board.edges.at(make_edge(board.peg_at(0, 0), board.peg_at(1, 0))), 0);
  EXPECT_EQ(board.edges.at(make_edge(board.peg_at(1, 0), board.peg_at(2, 0))), 1);
  EXPECT_EQ(board.cur, 0);
}
