// Stage 6 acceptance check on real files: with highlight recovery the
// blown-out area shrinks and the rebuilt highlights are not pink.

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iostream>
#include <string>

#include "support/test_data.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

namespace pl = rawdev::pipeline;

struct Blown {
  double fraction = 0.0;  // pixels with a channel at the top 8-bit value
  double magenta = 0.0;   // mean of min(R, B) - G over pixels that were blown without recovery
};

[[nodiscard]] Blown measure(const pl::RgbImage& image, const pl::RgbImage& reference_blown_mask_source) {
  Blown result;
  std::size_t blown = 0;
  std::size_t was_blown = 0;
  double magenta = 0.0;
  const auto r = image.plane_data(0);
  const auto g = image.plane_data(1);
  const auto b = image.plane_data(2);
  const auto mr = reference_blown_mask_source.plane_data(0);
  const auto mg = reference_blown_mask_source.plane_data(1);
  const auto mb = reference_blown_mask_source.plane_data(2);
  constexpr float top = 254.5F / 255.0F;
  for (std::size_t i = 0; i < r.size(); ++i) {
    if (std::max({r[i], g[i], b[i]}) >= top) {
      ++blown;
    }
    if (std::max({mr[i], mg[i], mb[i]}) >= top) {
      ++was_blown;
      magenta += std::min(r[i], b[i]) - g[i];
    }
  }
  result.fraction = static_cast<double>(blown) / static_cast<double>(r.size());
  result.magenta = was_blown == 0 ? 0.0 : magenta / static_cast<double>(was_blown);
  return result;
}

class HighlightSampleTest : public ::testing::TestWithParam<const char*> {};

TEST_P(HighlightSampleTest, RecoveryShrinksBlownAreaWithoutPinkCast) {
  const auto path = rawdev::test::sample(GetParam());
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto raw = rawdev::io::load_raw(path);
  ASSERT_TRUE(raw.has_value()) << raw.error().message;
  const auto clipped = pl::develop(*raw);
  const auto recovered = pl::develop(*raw, {.highlight_recovery = true});
  ASSERT_TRUE(clipped && recovered);

  const Blown before = measure(*clipped, *clipped);
  const Blown after = measure(*recovered, *clipped);
  std::cout << "[ BLOWN    ] " << GetParam() << ": " << before.fraction * 100.0 << " % -> " << after.fraction * 100.0
            << " %, magenta tint in rebuilt area " << after.magenta << '\n';
  if (before.fraction < 0.001) {
    GTEST_SKIP() << "almost no blown highlights in this sample";
  }
  EXPECT_LT(after.fraction, before.fraction * 0.5) << "blown area should at least halve";
  EXPECT_LT(after.magenta, 0.02) << "rebuilt highlights must not turn pink";
}

INSTANTIATE_TEST_SUITE_P(Cameras, HighlightSampleTest,
                         // The CI sample with the most blown highlights (bright sky).
                         ::testing::Values("apple_iphone_xs_bayer.dng"), [](const auto& test) {
                           std::string name = test.param;
                           std::ranges::replace_if(
                               name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) == 0; }, '_');
                           return name;
                         });

}  // namespace
