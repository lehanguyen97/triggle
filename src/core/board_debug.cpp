#include "board_debug.h"

#include <map>
#include <sstream>

// NOTE: written against the snake_case Board API (used_pegs, num_players).
// Those get snake_cased when src/ rename is confirmed; this file is new code
// so its own identifiers are snake_case.

std::string board_to_ascii(const Board& board) {
  std::ostringstream out;
  out << "pegs=" << board.pegs.size() << " lines=" << board.candidate_bands.size()
      << " tris=" << board.tris.size() << " bands=" << board.placed_bands.size()
      << " edges=" << board.edges.size() << " cur=" << board.cur << " scores=["
      << board.scores[0] << "," << board.scores[1] << "," << board.scores[2]
      << "," << board.scores[3] << "]\n";
  if (board.pegs.empty()) {
    return out.str();
  }
  int min_r = board.pegs[0].r, max_r = board.pegs[0].r;
  std::map<int, std::map<int, int>> at;  // r -> (q -> peg idx)
  for (int i = 0; i < (int)board.pegs.size(); ++i) {
    const Peg& p = board.pegs[i];
    if (p.r < min_r) min_r = p.r;
    if (p.r > max_r) max_r = p.r;
    at[p.r][p.q] = i;
  }
  for (int r = min_r; r <= max_r; ++r) {
    out << "r=" << r << ":";
    int pad = r - min_r;
    for (int k = 0; k < pad; ++k) out << " ";
    auto it = at.find(r);
    if (it == at.end()) {
      out << "\n";
      continue;
    }
    for (const auto& [q, idx] : it->second) {
      (void)q;
      bool used = board.used_pegs.find(idx) != board.used_pegs.end();
      out << " " << (used ? 'o' : '.');
    }
    out << "\n";
  }
  return out.str();
}

std::string bands_to_ascii(const Board& board) {
  std::ostringstream out;
  for (int i = 0; i < (int)board.placed_bands.size(); ++i) {
    out << "band[" << i << "]:";
    for (int k = 0; k < 4; ++k) {
      int idx = board.placed_bands[i].pegs[k];
      out << " " << idx;
      if (idx >= 0 && idx < (int)board.pegs.size()) {
        out << "(q=" << board.pegs[idx].q << ",r=" << board.pegs[idx].r << ")";
      }
    }
    out << "\n";
  }
  for (const auto& [e, owner] : board.edges) {
    out << "edge(" << e.a << "-" << e.b << "):" << owner << "\n";
  }
  return out.str();
}
