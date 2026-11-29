#include "test_cases.h"

#include <iostream>
#include <iterator>
#include <utility>

namespace {
struct TestCase {
  const char* name;
  void (*run)();
};

constexpr TestCase TEST_CASES[] = {
  {"TC-01 topology counts, positions, and deterministic order", test_tc01_topology_and_order},
  {"TC-02 placement legality matrix", test_tc02_placement_matrix},
  {"TC-02 all-candidate pair enumeration", test_all_candidate_enumeration},
  {"Triangle center and vertex-order-independent orientation", test_triangle_queries},
  {"TC-03 exact claim, score, owner, and turn sequence", test_tc03_claim_score_turn},
  {"TC-04 byte-identical replay state", test_tc04_replay_determinism},
  {"TC-08 last-token victory and degenerate construction", test_tc08_terminal_rules},
  {"TC-08 scoring exhaustion with legal non-scoring bands and shared winners", test_near_exhaustion_shared_winners},
  {"Deterministic token-limited multi-claim overflow", test_multi_claim_overflow},
  {"Pure has_scoring_move without speculative placement", test_has_scoring_move_purity},
  {"Positive constructor arguments initialize every token slot", test_positive_constructor_arguments},
  {"Maximum supported radius and signed 8-bit coordinate boundaries", test_maximum_supported_radius},
  {"First placer wins shared-edge ownership", test_first_placer_edge_ownership},
  {"Camera known center/corner rays with zero-to-one depth", test_camera_center_and_corner_rays},
  {"Camera orbit and zoom distance clamps", test_camera_orbit_and_zoom},
  {"Camera positive-size aspect updates", test_camera_aspect_updates},
  {"Camera rejects zero-size viewports and non-invertible matrices", test_camera_invalid_rays},
};
} // namespace

int main() {
  for (const TestCase& test_case : TEST_CASES) {
    test_case.run();
    std::cout << "[PASS] " << test_case.name << '\n';
  }
  std::cout << std::size(TEST_CASES) << '/' << std::size(TEST_CASES) << " test cases passed\n";
  return 0;
}
