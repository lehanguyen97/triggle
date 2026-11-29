#include "test_cases.h"

#include "board.h"
#include "test_assert.h"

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
  CHECK(std::abs(actual - expected) <= tolerance);
}

void check_vec_near(const glm::vec3& actual, const glm::vec3& expected, float tolerance = 1.0e-5F) {
  CHECK(glm::length(actual - expected) <= tolerance);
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
    CHECK(line.pegs[i] >= 0);
  }
  return line;
}

Triangle triangle_from_coords(const Board& board, const std::array<AxialCoord, 3>& coords) {
  Triangle triangle{};
  for (int i = 0; i < 3; ++i) {
    triangle.pegs[i] = board.peg_at(coords[i].q, coords[i].r);
    CHECK(triangle.pegs[i] >= 0);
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
  CHECK(false);
  return -1;
}

int band_index_with_edge(const Board& board, int a, int b) {
  for (int i = 0; i < static_cast<int>(board.candidate_bands.size()); ++i) {
    if (line_has_edge(board.candidate_bands[i], a, b)) {
      return i;
    }
  }
  CHECK(false);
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
  CHECK(already_claimed == 23);
  board.pieces_remaining[0] = 25 - board.scores[0];
  board.pieces_remaining[1] = 25 - board.scores[1];
  board.edges.emplace(make_edge(a, b), 1);
  board.edges.emplace(make_edge(a, c), 1);
  const Line first_band = board.candidate_bands[band_index_with_edge(board, a, b)];
  const Line second_band = board.candidate_bands[band_index_with_edge(board, a, c)];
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
  const Line first_band = board.candidate_bands[band_index_with_edge(board, a, c)];
  const Line second_band = board.candidate_bands[band_index_with_edge(board, a, d)];
  board.placed_bands.push_back(first_band);
  board.placed_bands.push_back(second_band);
  for (const Line& line : board.placed_bands) {
    board.used_pegs.insert(std::begin(line.pegs), std::end(line.pegs));
  }
  return board;
}
} // namespace

void test_tc01_topology_and_order() {
  Board board(5);
  CHECK(board.pegs.size() == 91);
  CHECK(board.candidate_bands.size() == 174);
  CHECK(board.tris.size() == 150);

  const float sin60 = std::sin(glm::radians(60.0F));
  int expected_peg = 0;
  for (int q = -5; q <= 5; ++q) {
    for (int r = -5; r <= 5; ++r) {
      const int s = -q - r;
      if (std::max({std::abs(q), std::abs(r), std::abs(s)}) > 5) {
        continue;
      }
      CHECK(expected_peg < static_cast<int>(board.pegs.size()));
      const Peg& peg = board.pegs[expected_peg];
      CHECK(peg.q == q);
      CHECK(peg.r == r);
      check_near(peg.pos.x, static_cast<float>(q) * 0.7F + static_cast<float>(r) * 0.35F);
      check_near(peg.pos.y, 0.15F);
      check_near(peg.pos.z, static_cast<float>(r) * 0.7F * sin60);
      CHECK(board.peg_at(q, r) == expected_peg);
      ++expected_peg;
    }
  }
  CHECK(expected_peg == 91);
  CHECK(board.peg_at(6, 0) == -1);
  CHECK(board.peg_at(0, 6) == -1);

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
        CHECK(expected_band < static_cast<int>(board.candidate_bands.size()));
        for (int step = 0; step < 4; ++step) {
          CHECK(board.candidate_bands[expected_band].pegs[step] == expected_pegs[step]);
        }
        ++expected_band;
      }
    }
  }
  CHECK(expected_band == 174);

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
        CHECK(expected_triangle < static_cast<int>(board.tris.size()));
        const Triangle& triangle = board.tris[expected_triangle];
        for (int vertex = 0; vertex < 3; ++vertex) {
          const Peg& peg = board.pegs[triangle.pegs[vertex]];
          CHECK(peg.q == triangle_coords[vertex].q);
          CHECK(peg.r == triangle_coords[vertex].r);
        }
        CHECK(triangle.owner == -1);
        ++expected_triangle;
      }
    }
  }
  CHECK(expected_triangle == 150);
}

void test_tc02_placement_matrix() {
  Board board(2);
  const Line first = board.candidate_bands.front();
  CHECK(board.can_place(first));
  CHECK(board.place_band(first) == 0);
  CHECK(!board.can_place(first));

  bool found_non_touching = false;
  bool found_touching_with_new_edge = false;
  for (const Line& line : board.candidate_bands) {
    if (same_line(line, first)) {
      continue;
    }
    const bool touching = std::any_of(std::begin(line.pegs), std::end(line.pegs),
      [&](int peg) { return board.used_pegs.find(peg) != board.used_pegs.end(); });
    if (!touching) {
      CHECK(!board.can_place(line));
      found_non_touching = true;
    } else if (!all_edges_present(board, line)) {
      CHECK(board.can_place(line));
      found_touching_with_new_edge = true;
    }
  }
  CHECK(found_non_touching);
  CHECK(found_touching_with_new_edge);

  Board edge_guard(2);
  for (int i = 0; i < 3; ++i) {
    edge_guard.edges.emplace(make_edge(first.pegs[i], first.pegs[i + 1]), 0);
  }
  CHECK(!edge_guard.can_place(first));

  Board finished_guard(2);
  finished_guard.finished = true;
  CHECK(!finished_guard.can_place(finished_guard.candidate_bands.front()));
}

void test_all_candidate_enumeration() {
  Board board(2);
  const int a = board.peg_at(0, 0);
  const int b = board.peg_at(1, 0);
  const std::vector<Line> matches = board.find_lines(a, b);
  CHECK(matches.size() == 2);

  std::vector<Line> expected;
  for (const Line& line : board.candidate_bands) {
    if (line_contains_peg(line, a) && line_contains_peg(line, b)) {
      expected.push_back(line);
    }
  }
  CHECK(matches.size() == expected.size());
  for (int i = 0; i < static_cast<int>(matches.size()); ++i) {
    CHECK(same_line(matches[i], expected[i]));
  }
  CHECK(board.find_lines(-1, b).empty());
  CHECK(board.find_lines(a, board.pegs.size()).empty());
}

void test_triangle_queries() {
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
  CHECK(board.triangle_orientation(two_at_r_min) == TriangleOrientation::Down);
  CHECK(board.triangle_orientation(one_at_r_min) == TriangleOrientation::Up);

  std::array<int, 3> order{0, 1, 2};
  do {
    Triangle reordered{};
    for (int i = 0; i < 3; ++i) {
      reordered.pegs[i] = two_at_r_min.pegs[order[i]];
    }
    CHECK(board.triangle_orientation(reordered) == TriangleOrientation::Down);
    check_vec_near(board.triangle_center(reordered), down_center);
  } while (std::next_permutation(order.begin(), order.end()));

  order = {0, 1, 2};
  do {
    Triangle reordered{};
    for (int i = 0; i < 3; ++i) {
      reordered.pegs[i] = one_at_r_min.pegs[order[i]];
    }
    CHECK(board.triangle_orientation(reordered) == TriangleOrientation::Up);
    check_vec_near(board.triangle_center(reordered), up_center);
  } while (std::next_permutation(order.begin(), order.end()));
}

void test_tc03_claim_score_turn() {
  Board board(2);
  const std::array<Line, 3> lines = tc03_lines(board);
  CHECK(board.can_place(lines[0]));
  CHECK(board.place_band(lines[0]) == 0);
  CHECK(board.scores[0] == 0);
  CHECK(board.scores[1] == 0);
  CHECK(board.cur == 1);
  CHECK(board.winners().empty());

  CHECK(board.can_place(lines[1]));
  CHECK(board.place_band(lines[1]) == 0);
  CHECK(board.scores[0] == 0);
  CHECK(board.scores[1] == 0);
  CHECK(board.cur == 0);
  CHECK(board.winners().empty());

  CHECK(board.can_place(lines[2]));
  CHECK(board.place_band(lines[2]) == 1);
  const int target = triangle_index(board, {{{0, 0}, {1, 0}, {0, 1}}});
  CHECK(board.tris[target].owner == 0);
  CHECK(board.scores[0] == 1);
  CHECK(board.scores[1] == 0);
  CHECK(board.cur == 1);
  CHECK(!board.finished);
  CHECK(board.winners().empty());
  CHECK(board.pieces_remaining[0] == 20);
  for (int player = 1; player < 4; ++player) {
    CHECK(board.pieces_remaining[player] == 21);
  }
}

void test_tc04_replay_determinism() {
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
    CHECK(left_accepted == 1);
    CHECK(right_accepted == 1);
    CHECK(board_state_bytes(left) == board_state_bytes(right));
  }
  CHECK(left.placed_bands.size() == 10);
  CHECK(right.placed_bands.size() == 10);
}

void test_tc08_terminal_rules() {
  Board board(2, 1);
  const std::array<Line, 3> lines = tc03_lines(board);
  CHECK(board.place_band(lines[0]) == 0);
  CHECK(!board.finished);
  CHECK(board.winners().empty());
  CHECK(board.place_band(lines[1]) == 0);
  CHECK(!board.finished);
  CHECK(board.winners().empty());
  CHECK(board.place_band(lines[2]) == 1);
  CHECK(board.finished);
  CHECK(board.pieces_remaining[0] == 0);
  CHECK(board.pieces_remaining[1] == 1);
  CHECK(board.cur == 1);
  CHECK(board.winners() == std::vector<int>{0});
  for (const Line& line : board.candidate_bands) {
    CHECK(!board.can_place(line));
  }

  Board last_token_precedence(2, 1);
  const std::array<Line, 3> precedence_lines = tc03_lines(last_token_precedence);
  last_token_precedence.place_band(precedence_lines[0]);
  last_token_precedence.place_band(precedence_lines[1]);
  last_token_precedence.scores[1] = 5;
  CHECK(last_token_precedence.place_band(precedence_lines[2]) == 1);
  CHECK(last_token_precedence.finished);
  CHECK(last_token_precedence.pieces_remaining[0] == 0);
  CHECK(last_token_precedence.winners() == std::vector<int>{0});

  Board degenerate(0);
  CHECK(degenerate.finished);
  CHECK(degenerate.winners() == std::vector<int>({0, 1}));
  CHECK(degenerate.pegs.size() == 1);
  CHECK(degenerate.candidate_bands.empty());
  CHECK(degenerate.tris.empty());

  Board radius_one(1);
  CHECK(radius_one.finished);
  CHECK(radius_one.candidate_bands.empty());
}

void test_near_exhaustion_shared_winners() {
  Board board = near_exhaustion_fixture();
  const Line finishing_band = line_from_coords(board, {{{-1, 2}, {0, 1}, {1, 0}, {2, -1}}});
  CHECK(board.has_scoring_move());
  CHECK(board.can_place(finishing_band));
  bool found_legal_non_scoring_alternative = false;
  for (const Line& line : board.candidate_bands) {
    if (!same_line(line, finishing_band) && board.can_place(line)) {
      found_legal_non_scoring_alternative = true;
      break;
    }
  }
  CHECK(found_legal_non_scoring_alternative);
  CHECK(board.place_band(finishing_band) == 1);
  CHECK(board.scores[0] == 12);
  CHECK(board.scores[1] == 12);
  CHECK(board.pieces_remaining[0] == 13);
  CHECK(board.pieces_remaining[1] == 13);
  CHECK(board.cur == 1);
  CHECK(board.finished);
  CHECK(board.winners() == std::vector<int>({0, 1}));
  for (const Line& line : board.candidate_bands) {
    CHECK(!board.can_place(line));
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
  CHECK(found_legal_non_scoring_band);
  const std::vector<std::byte> before_query = board_state_bytes(continuation);
  CHECK(!continuation.has_scoring_move());
  CHECK(board_state_bytes(continuation) == before_query);
  CHECK(continuation.winners().empty());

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
  CHECK(transferred_score);
  CHECK(non_tied.place_band(finishing_band) == 1);
  CHECK(non_tied.finished);
  CHECK(non_tied.scores[0] == 11);
  CHECK(non_tied.scores[1] == 13);
  CHECK(non_tied.winners() == std::vector<int>{1});
}

void test_multi_claim_overflow() {
  Board board = multi_claim_fixture();
  const Line finishing_band = line_from_coords(board, {{{-2, 0}, {-1, 0}, {0, 0}, {1, 0}}});
  const int two_at_r_min_index = triangle_index(board, {{{0, 0}, {1, 0}, {0, 1}}});
  const int one_at_r_min_index = triangle_index(board, {{{0, 0}, {1, 0}, {1, -1}}});
  CHECK(one_at_r_min_index < two_at_r_min_index);
  CHECK(board.tris[two_at_r_min_index].owner == -1);
  CHECK(board.tris[one_at_r_min_index].owner == -1);
  CHECK(board.can_place(finishing_band));
  CHECK(board.place_band(finishing_band) == 1);
  CHECK(board.finished);
  CHECK(board.pieces_remaining[0] == 0);
  CHECK(board.scores[0] == 1);
  CHECK(board.cur == 1);
  CHECK(board.winners() == std::vector<int>{0});
  CHECK(board.tris[one_at_r_min_index].owner == 0);
  CHECK(board.tris[two_at_r_min_index].owner == -1);
  int claimed_triangles = 0;
  for (const Triangle& triangle : board.tris) {
    if (triangle.owner == 0) {
      ++claimed_triangles;
    }
  }
  CHECK(claimed_triangles == 1);

  Board replay = multi_claim_fixture();
  CHECK(replay.place_band(finishing_band) == 1);
  CHECK(board_state_bytes(board) == board_state_bytes(replay));
}

void test_has_scoring_move_purity() {
  Board initial(2);
  const std::vector<std::byte> initial_before = board_state_bytes(initial);
  CHECK(!initial.finished);
  CHECK(initial.has_scoring_move());
  CHECK(board_state_bytes(initial) == initial_before);

  Board board(2);
  const std::array<Line, 3> lines = tc03_lines(board);
  board.place_band(lines[0]);
  board.place_band(lines[1]);
  const std::vector<std::byte> before_query = board_state_bytes(board);
  CHECK(board.has_scoring_move());
  CHECK(board.has_scoring_move());
  CHECK(board_state_bytes(board) == before_query);

  Board finished = board;
  finished.finished = true;
  const std::vector<std::byte> finished_before = board_state_bytes(finished);
  CHECK(!finished.has_scoring_move());
  CHECK(board_state_bytes(finished) == finished_before);

  Board exhausted = near_exhaustion_fixture();
  exhausted.place_band(line_from_coords(exhausted, {{{-1, 2}, {0, 1}, {1, 0}, {2, -1}}}));
  exhausted.finished = false;
  const std::vector<std::byte> exhausted_before = board_state_bytes(exhausted);
  CHECK(!exhausted.has_scoring_move());
  CHECK(board_state_bytes(exhausted) == exhausted_before);

  Board illegal(2);
  const int a = illegal.peg_at(0, 0);
  const int b = illegal.peg_at(1, 0);
  const int c = illegal.peg_at(0, 1);
  illegal.edges.emplace(make_edge(a, b), 0);
  illegal.edges.emplace(make_edge(a, c), 0);
  illegal.placed_bands.push_back(illegal.candidate_bands.front());
  illegal.used_pegs.clear();
  CHECK(!illegal.has_scoring_move());
}

void test_positive_constructor_arguments() {
  Board defaults(5);
  CHECK(defaults.num_players == 2);
  CHECK(defaults.cur == 0);
  CHECK(!defaults.finished);
  for (int score : defaults.scores) {
    CHECK(score == 0);
  }
  for (int remaining : defaults.pieces_remaining) {
    CHECK(remaining == 21);
  }

  Board custom(2, 3);
  for (int remaining : custom.pieces_remaining) {
    CHECK(remaining == 3);
  }
  CHECK(!custom.finished);

  Board minimum_radius(0, 1);
  CHECK(minimum_radius.finished);
  CHECK(minimum_radius.winners() == std::vector<int>({0, 1}));
}

void test_maximum_supported_radius() {
  constexpr int MAX_RADIUS = 127;
  Board board(MAX_RADIUS);
  CHECK(board.pegs.size() == 48769);
  CHECK(board.candidate_bands.size() == 144012);
  CHECK(board.tris.size() == 96774);
  CHECK(board.peg_at(-MAX_RADIUS, 0) >= 0);
  CHECK(board.peg_at(MAX_RADIUS, 0) >= 0);
  CHECK(board.peg_at(0, -MAX_RADIUS) >= 0);
  CHECK(board.peg_at(0, MAX_RADIUS) >= 0);
  CHECK(board.peg_at(-MAX_RADIUS, MAX_RADIUS) >= 0);
  CHECK(board.peg_at(MAX_RADIUS, -MAX_RADIUS) >= 0);
  CHECK(board.peg_at(MAX_RADIUS + 1, 0) == -1);
  CHECK(board.peg_at(0, MAX_RADIUS + 1) == -1);
  CHECK(board.pegs[board.peg_at(0, 0)].pos.y == 0.15F);
  CHECK(!board.finished);
  CHECK(board.has_scoring_move());
}

void test_first_placer_edge_ownership() {
  Board board(2);
  const Line first = line_from_coords(board, {{{-2, 0}, {-1, 0}, {0, 0}, {1, 0}}});
  const Line second = line_from_coords(board, {{{-1, 0}, {0, 0}, {1, 0}, {2, 0}}});
  CHECK(board.place_band(first) == 0);
  CHECK(board.can_place(second));
  CHECK(board.place_band(second) == 0);
  CHECK(board.edges.at(make_edge(board.peg_at(-1, 0), board.peg_at(0, 0))) == 0);
  CHECK(board.edges.at(make_edge(board.peg_at(0, 0), board.peg_at(1, 0))) == 0);
  CHECK(board.edges.at(make_edge(board.peg_at(1, 0), board.peg_at(2, 0))) == 1);
  CHECK(board.cur == 0);
}
