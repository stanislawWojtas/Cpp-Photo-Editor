#pragma once

// The Fujifilm X-Trans 6 x 6 colour filter tile as dcraw and LibRaw know it
// (X-Pro1 and later). Every 3 x 3 window of it holds red, green and blue;
// each aligned 3 x 3 block holds 2 red, 5 green and 2 blue photosites.
//
//   G G R G G B
//   G G B G G R
//   B R G R B G
//   G G B G G R
//   G G R G G B
//   R B G B R G

#include <cstddef>

import rawdev.io;

namespace rawdev::test {

[[nodiscard]] inline io::CfaPattern xtrans_pattern() {
  constexpr int tile[6][6] = {{1, 1, 0, 1, 1, 2}, {1, 1, 2, 1, 1, 0}, {2, 0, 1, 0, 2, 1},
                              {1, 1, 2, 1, 1, 0}, {1, 1, 0, 1, 1, 2}, {0, 2, 1, 2, 0, 1}};
  io::CfaPattern cfa{.period = 6};
  for (std::size_t row = 0; row < 6; ++row) {
    for (std::size_t col = 0; col < 6; ++col) {
      cfa.colors[(row * 6) + col] = static_cast<io::CfaColor>(tile[row][col]);
    }
  }
  return cfa;
}

}  // namespace rawdev::test
