// One simple test per stage 6 algorithm: tone curve, highlight recovery,
// saturation, automatic exposure, Gaussian blur, unsharp mask, bilateral
// filter, hot-pixel median.

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <variant>

// Imports rawdev.io: after every other #include.
#include "support/xtrans.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

namespace pl = rawdev::pipeline;

TEST(ToneCurve, KeepsEndpointsAndIsMonotone) {
  const auto curve = pl::ToneCurve::shadows_highlights(1.0F, -1.0F);
  EXPECT_FLOAT_EQ(curve(0.0F), 0.0F);
  EXPECT_FLOAT_EQ(curve(1.0F), 1.0F);
  EXPECT_GT(curve(0.25F), 0.3F);  // shadows lifted
  EXPECT_LT(curve(0.75F), 0.7F);  // highlights lowered
  float previous = 0.0F;
  for (int i = 0; i <= 1000; ++i) {
    const float y = curve(static_cast<float>(i) / 1000.0F);
    ASSERT_GE(y, previous) << "at " << i;
    previous = y;
  }
  EXPECT_TRUE(pl::ToneCurve::shadows_highlights(0.0F, 0.0F).is_identity());
}

TEST(HighlightRecovery, ClippedGreenDoesNotTurnPink) {
  // Green clipped at the sensor, red and blue above it after white balance:
  // clipped, this pixel would be magenta.
  const auto rgb = pl::recover_highlight({1.2F, 1.0F, 1.15F}, {false, true, false});
  EXPECT_FLOAT_EQ(rgb[1], 1.2F);  // green rebuilt from the brightest unclipped channel
  EXPECT_GE(rgb[1], rgb[0]);
  EXPECT_GE(rgb[1], rgb[2]);
  // The roll-off keeps such values below 1 instead of clipping them.
  EXPECT_LT(pl::highlight_shoulder(1.2F), 1.0F);
  EXPECT_GT(pl::highlight_shoulder(1.2F), pl::highlight_shoulder(1.0F));
  EXPECT_FLOAT_EQ(pl::highlight_shoulder(0.5F), 0.5F);
}

TEST(Saturation, KeepsLuminanceAndGrey) {
  const auto luminance = [](const std::array<float, 3>& c) {
    return (0.2627F * c[0]) + (0.6780F * c[1]) + (0.0593F * c[2]);
  };
  const std::array<float, 3> colour{0.6F, 0.3F, 0.1F};
  const auto stronger = pl::saturate(colour, 1.8F);
  EXPECT_NEAR(luminance(stronger), luminance(colour), 1e-6F);
  const auto grey = pl::saturate(colour, 0.0F);
  EXPECT_NEAR(grey[0], grey[1], 1e-6F);
  EXPECT_NEAR(grey[1], grey[2], 1e-6F);
}

TEST(AutoExposure, BringsMedianToMidGrey) {
  // A uniform image one stop below 18 % grey needs +1 EV.
  const float encoded = pl::srgb_encode(0.09F);
  const pl::RgbImage image(32, 32, encoded);
  EXPECT_NEAR(pl::auto_exposure_delta(image), 1.0, 0.05);
}

TEST(GaussianBlur, LeavesAConstantImageUnchanged) {
  const pl::RgbImage image(20, 13, 0.4F);
  pl::RgbImage blurred;
  pl::GaussianBlurStage{}.process(image, blurred, {.sigma = 2.0F});
  for (const float v : blurred.data()) {
    ASSERT_NEAR(v, 0.4F, 1e-5F);
  }
}

TEST(UnsharpMask, IncreasesContrastAtAnEdge) {
  pl::RgbImage image(20, 4, 0.3F);
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t y = 0; y < 4; ++y) {
      for (std::size_t x = 10; x < 20; ++x) {
        image.plane(c)[y, x] = 0.7F;
      }
    }
  }
  pl::RgbImage sharpened;
  pl::UnsharpMaskStage{}.process(image, sharpened, {.amount = 1.0F, .sigma = 1.0F});
  EXPECT_LT((sharpened.plane(0)[1, 9]), 0.3F);           // dark side gets darker
  EXPECT_GT((sharpened.plane(0)[1, 10]), 0.7F);          // bright side gets brighter
  EXPECT_NEAR((sharpened.plane(0)[1, 0]), 0.3F, 1e-5F);  // flat areas unchanged
}

TEST(Bilateral, SmoothsNoiseButKeepsEdges) {
  pl::RgbImage image(16, 16);
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t y = 0; y < 16; ++y) {
      for (std::size_t x = 0; x < 16; ++x) {
        const float base = x < 8 ? 0.2F : 0.8F;                   // strong edge
        const float noise = ((x + y) % 2 == 0) ? 0.01F : -0.01F;  // small noise
        image.plane(c)[y, x] = base + noise;
      }
    }
  }
  pl::RgbImage out;
  pl::BilateralStage{}.process(image, out, {.sigma_spatial = 1.5F, .sigma_range = 0.05F});
  EXPECT_NEAR((out.plane(1)[8, 4]), 0.2F, 0.004F);  // noise mostly gone
  EXPECT_NEAR((out.plane(1)[8, 7]), 0.2F, 0.01F);   // next to the edge: not blurred across it
  EXPECT_NEAR((out.plane(1)[8, 8]), 0.8F, 0.01F);
}

TEST(HotPixel, IsReplacedByTheMedianOfItsNeighbours) {
  pl::BayerFrame frame{.mosaic = rawdev::core::Image<float, 1>(12, 12, 0.2F),
                       .cfa = rawdev::io::CfaPattern{{rawdev::io::CfaColor::Red, rawdev::io::CfaColor::Green,
                                                      rawdev::io::CfaColor::Green2, rawdev::io::CfaColor::Blue}}};
  frame.mosaic.plane(0)[6, 6] = 1.0F;   // hot
  frame.mosaic.plane(0)[2, 3] = 0.25F;  // ordinary variation stays
  const pl::SensorFrame in = frame;
  pl::SensorFrame out;
  pl::HotPixelStage{}.process(in, out, {});
  const auto plane = std::get<pl::BayerFrame>(out).mosaic.plane(0);
  EXPECT_FLOAT_EQ((plane[6, 6]), 0.2F);
  EXPECT_FLOAT_EQ((plane[2, 3]), 0.25F);
}

TEST(HotPixel, XTransUsesTheSameColourNeighboursOfItsTile) {
  pl::BayerFrame frame{.mosaic = rawdev::core::Image<float, 1>(12, 12, 0.2F), .cfa = rawdev::test::xtrans_pattern()};
  frame.mosaic.plane(0)[6, 6] = 1.0F;   // hot green (tile position 0, 0)
  frame.mosaic.plane(0)[6, 8] = 0.9F;   // hot red (tile position 0, 2)
  frame.mosaic.plane(0)[2, 3] = 0.25F;  // ordinary variation stays
  const pl::SensorFrame in = frame;
  pl::SensorFrame out;
  pl::HotPixelStage{}.process(in, out, {});
  const auto plane = std::get<pl::BayerFrame>(out).mosaic.plane(0);
  EXPECT_FLOAT_EQ((plane[6, 6]), 0.2F);
  EXPECT_FLOAT_EQ((plane[6, 8]), 0.2F);
  EXPECT_FLOAT_EQ((plane[2, 3]), 0.25F);
}

}  // namespace
