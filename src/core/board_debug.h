#pragma once
#include <string>

#include "board.h"

// Pure-logic text views for M0, no GPU includes. ASCII only.
// board_to_ascii: header counts + one row per r (`/` = free peg, `o` = used peg).
// bands_to_ascii: band index quads + edge owner list. Enough to eyeball TC-01..06.
std::string board_to_ascii(const Board& board);
std::string bands_to_ascii(const Board& board);
