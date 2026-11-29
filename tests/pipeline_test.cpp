// Tests of the stage 3 pipeline algorithms, each against its own acceptance
// criterion: black -> 0, grey card -> R = G = B, uniform Bayer -> uniform
// colour for every CFA layout, colour matrix round trips, LUT vs. formula,
// orientation of all eight EXIF cases.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>

// Imports rawdev.io: after every other #include.
#include "support/xtrans.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

namespace pl = rawdev::pipeline;
using rawdev::core::Image;
using rawdev::io::CfaColor;
using rawdev::io::CfaPattern;

constexpr CfaPattern rggb{{CfaColor::Red, CfaColor::Green, CfaColor::Green2, CfaColor::Blue}};
constexpr CfaPattern bggr{{CfaColor::Blue, CfaColor::Green, CfaColor::Green2, CfaColor::Red}};
constexpr CfaPattern grbg{{CfaColor::Green, CfaColor::Red, CfaColor::Blue, CfaColor::Green2}};
constexpr CfaPattern gbrg{{CfaColor::Green, CfaColor::Blue, CfaColor::Red, CfaColor::Green2}};

[[nodiscard]] std::size_t channel(CfaColor c) {
  return c == CfaColor::Green2 ? 1 : static_cast<std::size_t>(c);
}

/// Raw Bayer data where every photosite of colour c reads values[c].
[[nodiscard]] rawdev::io::BayerData uniform_bayer(const CfaPattern& cfa, std::size_t w, std::size_t h,
                                                  const std::array<std::uint16_t, 3>& values) {
  rawdev::io::BayerData bayer{.mosaic = Image<std::uint16_t, 1>(w, h), .cfa = cfa};
  auto plane = bayer.mosaic.plane(0);
  for (std::size_t y = 0; y < h; ++y) {
    for (std::size_t x = 0; x < w; ++x) {
      plane[y, x] = values[channel(cfa.at(y, x))];
    }
  }
  return bayer;
}

[[nodiscard]] pl::BlackLevelParams levels(unsigned black, unsigned white) {
  pl::BlackLevelParams params;
  params.black.common = black;
  params.white_level = white;
  return params;
}

// ---------------------------------------------------------------------------
// Black level
// ---------------------------------------------------------------------------

TEST(BlackLevelStage, BlackMapsToZeroAndWhiteToOne) {
  rawdev::io::BayerData bayer{.mosaic = Image<std::uint16_t, 1>(4, 2), .cfa = rggb};
  auto raw = bayer.mosaic.plane(0);
  raw[0, 0] = 512;    // black
  raw[0, 1] = 16384;  // white
  raw[0, 2] = 400;    // below black (noise)
  raw[0, 3] = 8448;   // half way
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, levels(512, 16384));

  const auto out = std::get<pl::BayerFrame>(frame).mosaic.plane(0);
  EXPECT_FLOAT_EQ((out[0, 0]), 0.0F);
  EXPECT_FLOAT_EQ((out[0, 1]), 1.0F);
  EXPECT_FLOAT_EQ((out[0, 2]), 0.0F);
  EXPECT_NEAR((out[0, 3]), 0.5F, 1e-6F);
}

TEST(BlackLevelStage, PerChannelBlackIsSubtractedPerColour) {
  auto bayer = uniform_bayer(rggb, 4, 4, {600, 520, 700});
  auto params = levels(500, 4500);
  params.black.per_channel = {100, 20, 200, 20};  // R, G, B, G2
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, params);
  for (const float v : std::get<pl::BayerFrame>(frame).mosaic.data()) {
    EXPECT_FLOAT_EQ(v, 0.0F);  // every photosite sits exactly on its own black level
  }
}

TEST(BlackLevelStage, PerChannelBlackFollowsTheXTransTile) {
  auto mosaic = uniform_bayer(rawdev::test::xtrans_pattern(), 13, 7, {600, 520, 700});  // not multiples of 6
  auto params = levels(500, 4500);
  params.black.per_channel = {100, 20, 200, 0};
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{mosaic}, frame, params);
  for (const float v : std::get<pl::BayerFrame>(frame).mosaic.data()) {
    EXPECT_FLOAT_EQ(v, 0.0F);
  }
}

TEST(BlackLevelStage, LinearRgbIsNormalisedPerPlane) {
  rawdev::io::LinearRgbData linear{.pixels = Image<std::uint16_t, 3>(2, 2, std::uint16_t{1000})};
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{linear}, frame, levels(0, 2000));
  ASSERT_TRUE(std::holds_alternative<pl::RgbImage>(frame));
  for (const float v : std::get<pl::RgbImage>(frame).data()) {
    EXPECT_FLOAT_EQ(v, 0.5F);
  }
}

// ---------------------------------------------------------------------------
// White balance + demosaicing
// ---------------------------------------------------------------------------

TEST(WhiteBalance, GreyCardBecomesNeutral) {
  // A grey card seen by a camera whose red and blue are weaker than green.
  const std::array<std::uint16_t, 3> grey{1000, 2000, 1250};
  auto bayer = uniform_bayer(rggb, 8, 8, grey);
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, levels(0, 4000));
  pl::WhiteBalanceStage{}.process(frame, frame, {.multipliers = {2.0F, 1.0F, 1.6F}});
  pl::RgbImage rgb;
  pl::BilinearDemosaicStage{}.process(frame, rgb, {});

  for (std::size_t i = 0; i < rgb.plane_size(); ++i) {
    EXPECT_FLOAT_EQ(rgb.plane_data(0)[i], rgb.plane_data(1)[i]);
    EXPECT_FLOAT_EQ(rgb.plane_data(2)[i], rgb.plane_data(1)[i]);
  }
}

TEST(WhiteBalance, MultipliesEveryXTransPhotositeByItsColour) {
  // Grey card on an X-Trans sensor: after white balance every photosite is equal.
  auto mosaic = uniform_bayer(rawdev::test::xtrans_pattern(), 12, 12, {1000, 2000, 1250});
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{mosaic}, frame, levels(0, 4000));
  pl::WhiteBalanceStage{}.process(frame, frame, {.multipliers = {2.0F, 1.0F, 1.6F}});
  for (const float v : std::get<pl::BayerFrame>(frame).mosaic.data()) {
    EXPECT_FLOAT_EQ(v, 0.5F);
  }
}

TEST(WhiteBalance, ClipsAtOneSoHighlightsStayNeutral) {
  auto bayer = uniform_bayer(rggb, 4, 4, {4000, 4000, 4000});
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, levels(0, 4000));
  pl::WhiteBalanceStage{}.process(frame, frame, {.multipliers = {2.2F, 1.0F, 1.5F}});
  for (const float v : std::get<pl::BayerFrame>(frame).mosaic.data()) {
    EXPECT_FLOAT_EQ(v, 1.0F);
  }
}

class UniformBayerTest : public ::testing::TestWithParam<CfaPattern> {};

TEST_P(UniformBayerTest, DemosaicGivesTheSameColourEverywhere) {
  const auto bayer = uniform_bayer(GetParam(), 7, 5, {1000, 2000, 3000});  // odd sizes: all borders
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, levels(0, 4000));
  pl::RgbImage rgb;
  pl::BilinearDemosaicStage{}.process(frame, rgb, {});

  ASSERT_EQ(rgb.width(), 7U);
  ASSERT_EQ(rgb.height(), 5U);
  for (std::size_t c = 0; c < 3; ++c) {
    for (const float v : rgb.plane_data(c)) {
      EXPECT_FLOAT_EQ(v, static_cast<float>(c + 1) * 0.25F) << "channel " << c;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Layouts, UniformBayerTest,
                         ::testing::Values(rggb, bggr, grbg, gbrg, rawdev::test::xtrans_pattern()),
                         [](const auto& test) {
                           std::string name = test.param.name();
                           std::ranges::replace(name, '-', '_');  // "X-Trans": test names allow no '-'
                           return name + std::to_string(test.index);
                         });

TEST(XTransDemosaic, EveryThreeByThreeWindowHoldsAllColours) {
  // The property the demosaicing relies on: then the 3 x 3 rule is enough
  // everywhere except at the image border.
  const auto cfa = rawdev::test::xtrans_pattern();
  for (std::size_t y = 6; y < 12; ++y) {
    for (std::size_t x = 6; x < 12; ++x) {
      std::array<int, 3> count{};
      for (std::size_t ny = y - 1; ny <= y + 1; ++ny) {
        for (std::size_t nx = x - 1; nx <= x + 1; ++nx) {
          ++count[channel(cfa.at(ny, nx))];
        }
      }
      EXPECT_TRUE(count[0] > 0 && count[1] > 0 && count[2] > 0) << y << ", " << x;
    }
  }
}

TEST(XTransDemosaic, AveragesTheSameColourNeighbours) {
  // Photosite value = 100 * row + column, so every mean is easy to check.
  const auto cfa = rawdev::test::xtrans_pattern();
  rawdev::io::BayerData mosaic{.mosaic = Image<std::uint16_t, 1>(12, 12), .cfa = cfa};
  auto plane = mosaic.mosaic.plane(0);
  for (std::size_t y = 0; y < 12; ++y) {
    for (std::size_t x = 0; x < 12; ++x) {
      plane[y, x] = static_cast<std::uint16_t>((100 * y) + x);
    }
  }
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{mosaic}, frame, levels(0, 2000));
  pl::RgbImage rgb;
  pl::BilinearDemosaicStage{}.process(frame, rgb, {});
  const auto value = [](std::size_t y, std::size_t x) { return static_cast<float>((100 * y) + x) / 2000.0F; };

  // Inside: (7, 7) is green (tile position 1, 1); its 3 x 3 window has red at
  // (6, 8) diagonal and (8, 7) direct, blue at (7, 8) direct and (8, 6)
  // diagonal. Direct neighbours count twice, diagonal ones once (as dcraw).
  ASSERT_EQ(cfa.at(7, 7), rawdev::io::CfaColor::Green);
  EXPECT_FLOAT_EQ((rgb.plane(1)[7, 7]), value(7, 7));  // measured value kept
  EXPECT_FLOAT_EQ((rgb.plane(0)[7, 7]), (value(6, 8) + (2.0F * value(8, 7))) / 3.0F);
  EXPECT_FLOAT_EQ((rgb.plane(2)[7, 7]), ((2.0F * value(7, 8)) + value(8, 6)) / 3.0F);

  // Corner: the cut 3 x 3 window at (0, 0) is all green, so red and blue come
  // from the 5 x 5 window: red at (0, 2), (2, 1); blue at (1, 2), (2, 0).
  EXPECT_FLOAT_EQ((rgb.plane(0)[0, 0]), (value(0, 2) + value(2, 1)) / 2.0F);
  EXPECT_FLOAT_EQ((rgb.plane(2)[0, 0]), (value(1, 2) + value(2, 0)) / 2.0F);
}

TEST(BilinearDemosaic, KeepsMeasuredValuesAndAveragesNeighbours) {
  // RGGB, one bright red photosite in the middle of a dark mosaic.
  rawdev::io::BayerData bayer{.mosaic = Image<std::uint16_t, 1>(5, 5), .cfa = rggb};
  bayer.mosaic.plane(0)[2, 2] = 4000;  // (2, 2) is red in RGGB
  pl::SensorFrame frame;
  pl::BlackLevelStage{}.process(rawdev::io::SensorData{bayer}, frame, levels(0, 4000));
  pl::RgbImage rgb;
  pl::BilinearDemosaicStage{}.process(frame, rgb, {});

  const auto red = rgb.plane(0);
  EXPECT_FLOAT_EQ((red[2, 2]), 1.0F);   // measured value kept
  EXPECT_FLOAT_EQ((red[2, 1]), 0.5F);   // green site: mean of 2 horizontal reds (1 and 0)
  EXPECT_FLOAT_EQ((red[1, 2]), 0.5F);   // green site: mean of 2 vertical reds
  EXPECT_FLOAT_EQ((red[1, 1]), 0.25F);  // blue site: mean of 4 diagonal reds
}

TEST(BilinearDemosaic, PassesLinearRgbThrough) {
  pl::SensorFrame frame = pl::RgbImage(3, 2, 0.25F);
  pl::RgbImage rgb;
  pl::BilinearDemosaicStage{}.process(frame, rgb, {});
  ASSERT_EQ(rgb.width(), 3U);
  for (const float v : rgb.data()) {
    EXPECT_FLOAT_EQ(v, 0.25F);
  }
}

// ---------------------------------------------------------------------------
// Colour
// ---------------------------------------------------------------------------

void expect_identity(const rawdev::core::Matrix3& m, double tolerance) {
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) {
      EXPECT_NEAR(m[r][c], r == c ? 1.0 : 0.0, tolerance) << r << ',' << c;
    }
  }
}

TEST(ColorSpaces, XyzRoundTrips) {
  expect_identity(rawdev::core::multiply(pl::xyz_to_srgb, pl::srgb_to_xyz), 1e-12);
  expect_identity(rawdev::core::multiply(pl::xyz_to_rec2020, pl::rec2020_to_xyz), 1e-12);
  expect_identity(rawdev::core::multiply(pl::rec2020_to_srgb, pl::srgb_to_rec2020), 1e-12);
}

TEST(ColorSpaces, WhiteStaysWhite) {
  // (1, 1, 1) is D65 in both spaces, so it must map to (1, 1, 1).
  const auto srgb = pl::apply(pl::rec2020_to_srgb, {1.0, 1.0, 1.0});
  for (const double v : srgb) {
    EXPECT_NEAR(v, 1.0, 5e-4);  // published matrices are rounded to 7 digits
  }
  const auto xyz = pl::apply(pl::srgb_to_xyz, {1.0, 1.0, 1.0});
  for (std::size_t i = 0; i < 3; ++i) {
    EXPECT_NEAR(xyz[i], pl::d65_white[i], 1e-4);
  }
}

TEST(ColorSpaces, Rec2020PrimariesAreOutsideSrgb) {
  // Pure Rec.2020 green needs negative red and blue in sRGB (wider gamut).
  const auto green = pl::apply(pl::rec2020_to_srgb, {0.0, 1.0, 0.0});
  EXPECT_LT(green[0], 0.0);
  EXPECT_LT(green[2], 0.0);
}

TEST(ColorMatrixStage, CameraWhiteMapsToWorkingWhite) {
  rawdev::io::RawMetadata meta;
  meta.color.xyz_to_camera = {{{0.6722, -0.0635, -0.0963}, {-0.4287, 1.2460, 0.2028}, {-0.0908, 0.2162, 0.5668}}};
  const auto m = pl::camera_to_rec2020(meta);
  const auto white = pl::apply(m, {1.0, 1.0, 1.0});
  for (const double v : white) {
    EXPECT_NEAR(v, 1.0, 1e-9);
  }

  pl::RgbImage rgb(2, 1, 0.5F);
  pl::ColorMatrixStage{}.process(rgb, rgb, {.matrix = m});
  for (const float v : rgb.data()) {
    EXPECT_NEAR(v, 0.5F, 1e-5F);
  }
}

TEST(ColorMatrixStage, MissingMatrixFallsBackToSrgb) {
  const rawdev::io::RawMetadata meta;  // all-zero matrix
  const auto m = pl::camera_to_rec2020(meta);
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) {
      EXPECT_DOUBLE_EQ(m[r][c], pl::srgb_to_rec2020[r][c]);
    }
  }
}

// ---------------------------------------------------------------------------
// Gamma LUT
// ---------------------------------------------------------------------------

static_assert(pl::srgb_lut.front() == 0.0F);
static_assert(pl::srgb_lut.back() == 1.0F);
static_assert(pl::srgb_encode(0.0F) == 0.0F && pl::srgb_encode(1.0F) == 1.0F, "usable at compile time");

[[nodiscard]] double srgb_formula(double v) {
  return v <= 0.0031308 ? 12.92 * v : (1.055 * std::pow(v, 1.0 / 2.4)) - 0.055;
}

TEST(GammaLut, TableEntriesMatchTheFormula) {
  for (std::size_t i = 0; i < pl::srgb_lut.size(); ++i) {
    const double x = static_cast<double>(i) / pl::gamma_lut_intervals;
    EXPECT_NEAR(pl::srgb_lut[i], srgb_formula(x), 1e-6) << "entry " << i;
  }
}

TEST(GammaLut, InterpolationStaysWithinTwoHundredthsOfASixteenBitStep) {
  double worst = 0.0;
  for (int i = 0; i <= 200000; ++i) {
    const double x = static_cast<double>(i) / 200000.0;
    worst = std::max(worst, std::abs(pl::srgb_encode(static_cast<float>(x)) - srgb_formula(x)));
  }
  EXPECT_LT(worst, 2e-5);  // one 16-bit step is 1.5e-5, one 8-bit step 3.9e-3
}

TEST(GammaLut, ClampsOutOfRangeInput) {
  EXPECT_EQ(pl::srgb_encode(-0.5F), 0.0F);
  EXPECT_EQ(pl::srgb_encode(2.0F), 1.0F);
  EXPECT_EQ(pl::srgb_encode(std::nanf("")), 0.0F);
}

TEST(GammaLut, ConstexprMathMatchesStd) {
  for (const double x : {0.001, 0.1, 0.5, 0.9, 1.0, 2.0, 10.0}) {
    EXPECT_NEAR(pl::cmath::log(x), std::log(x), 1e-12);
    EXPECT_NEAR(pl::cmath::exp(std::log(x)), x, 1e-12 * x);
  }
}

// ---------------------------------------------------------------------------
// Orientation
// ---------------------------------------------------------------------------

/// 3 x 2 image with value 10 * row + column in every plane.
[[nodiscard]] pl::RgbImage numbered() {
  pl::RgbImage image(3, 2);
  for (std::size_t c = 0; c < 3; ++c) {
    auto p = image.plane(c);
    for (std::size_t y = 0; y < 2; ++y) {
      for (std::size_t x = 0; x < 3; ++x) {
        p[y, x] = static_cast<float>((10 * y) + x);
      }
    }
  }
  return image;
}

struct OrientationCase {
  rawdev::io::Orientation orientation;
  std::size_t width;
  std::size_t height;
  std::array<float, 6> expected;  // row-major output
};

class OrientationTest : public ::testing::TestWithParam<OrientationCase> {};

TEST_P(OrientationTest, MapsPixelsAsExifDefines) {
  const auto input = numbered();
  pl::RgbImage output;
  pl::OrientationStage{}.process(input, output, {.orientation = GetParam().orientation});
  ASSERT_EQ(output.width(), GetParam().width);
  ASSERT_EQ(output.height(), GetParam().height);
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t i = 0; i < 6; ++i) {
      EXPECT_FLOAT_EQ(output.plane_data(c)[i], GetParam().expected[i]) << "index " << i;
    }
  }
}

// Input:  0  1  2
//        10 11 12
using O = rawdev::io::Orientation;
INSTANTIATE_TEST_SUITE_P(Exif, OrientationTest,
                         ::testing::Values(OrientationCase{O::Normal, 3, 2, {0, 1, 2, 10, 11, 12}},
                                           OrientationCase{O::MirrorHorizontal, 3, 2, {2, 1, 0, 12, 11, 10}},
                                           OrientationCase{O::Rotate180, 3, 2, {12, 11, 10, 2, 1, 0}},
                                           OrientationCase{O::MirrorVertical, 3, 2, {10, 11, 12, 0, 1, 2}},
                                           OrientationCase{O::Transpose, 2, 3, {0, 10, 1, 11, 2, 12}},
                                           OrientationCase{O::Rotate90CW, 2, 3, {10, 0, 11, 1, 12, 2}},
                                           OrientationCase{O::Transverse, 2, 3, {12, 2, 11, 1, 10, 0}},
                                           OrientationCase{O::Rotate90CCW, 2, 3, {2, 12, 1, 11, 0, 10}}),
                         [](const auto& test) {
                           return "Exif" + std::to_string(static_cast<int>(test.param.orientation));
                         });

[[nodiscard]] bool same_pixels(const pl::RgbImage& a, const pl::RgbImage& b) {
  if (a.width() != b.width() || a.height() != b.height()) {
    return false;
  }
  for (std::size_t c = 0; c < 3; ++c) {
    if (!std::ranges::equal(a.plane_data(c), b.plane_data(c))) {
      return false;
    }
  }
  return true;
}

TEST(RotateOrientation, EqualsTheCameraOrientationFollowedByClockwiseTurns) {
  // For every EXIF case: orienting with the composed value gives the same
  // pixels as orienting as shot and then turning 90 degrees clockwise n times.
  for (int exif = 1; exif <= 8; ++exif) {
    const auto camera = static_cast<O>(exif);
    pl::RgbImage expected;
    pl::OrientationStage{}.process(numbered(), expected, {.orientation = camera});
    for (int turns = 0; turns < 4; ++turns) {
      pl::RgbImage composed;
      pl::OrientationStage{}.process(numbered(), composed, {.orientation = pl::rotate_orientation(camera, turns)});
      EXPECT_TRUE(same_pixels(composed, expected)) << "exif " << exif << ", turns " << turns;
      pl::RgbImage turned;
      pl::OrientationStage{}.process(expected, turned, {.orientation = O::Rotate90CW});
      expected = std::move(turned);
    }
  }
}

TEST(RotateOrientation, TurnsWrapAroundAndMayBeNegative) {
  EXPECT_EQ(pl::rotate_orientation(O::Normal, 1), O::Rotate90CW);
  EXPECT_EQ(pl::rotate_orientation(O::Normal, -1), O::Rotate90CCW);
  EXPECT_EQ(pl::rotate_orientation(O::Rotate90CW, 3), O::Normal);
  EXPECT_EQ(pl::rotate_orientation(O::MirrorHorizontal, 2), O::MirrorVertical);
  EXPECT_EQ(pl::rotate_orientation(O::Transpose, 8), O::Transpose);
  EXPECT_EQ(pl::rotate_orientation(O::Rotate180, -6), O::Normal);
}

// ---------------------------------------------------------------------------
// White balance resolution
// ---------------------------------------------------------------------------

[[nodiscard]] rawdev::io::RawMetadata camera_metadata() {
  rawdev::io::RawMetadata meta;
  meta.color.xyz_to_camera = {{{0.6722, -0.0635, -0.0963}, {-0.4287, 1.2460, 0.2028}, {-0.0908, 0.2162, 0.5668}}};
  meta.white_balance.as_shot = std::array<float, 4>{2.0F, 1.0F, 1.5F, 1.0F};
  return meta;
}

TEST(ResolveWhiteBalance, AsShotIsNormalisedToSmallestOne) {
  auto meta = camera_metadata();
  meta.white_balance.as_shot = std::array<float, 4>{4096.0F, 2048.0F, 3072.0F, 2048.0F};
  const auto wb = pl::resolve_white_balance(pl::AsShotWhiteBalance{}, meta);
  ASSERT_TRUE(wb.has_value());
  EXPECT_FLOAT_EQ((*wb)[0], 2.0F);
  EXPECT_FLOAT_EQ((*wb)[1], 1.0F);
  EXPECT_FLOAT_EQ((*wb)[2], 1.5F);
}

TEST(ResolveWhiteBalance, D65TemperatureMatchesDaylightFromMatrix) {
  const auto meta = camera_metadata();
  const auto daylight = pl::resolve_white_balance(pl::DaylightWhiteBalance{}, meta);
  const auto d65 = pl::resolve_white_balance(pl::TemperatureWhiteBalance{.kelvin = 6504.0}, meta);
  ASSERT_TRUE(daylight.has_value());
  ASSERT_TRUE(d65.has_value());
  for (std::size_t c = 0; c < 3; ++c) {
    EXPECT_NEAR((*d65)[c], (*daylight)[c], 0.01F) << "channel " << c;
  }
}

TEST(ResolveWhiteBalance, WarmerLightNeedsMoreBlue) {
  const auto meta = camera_metadata();
  const auto tungsten = pl::resolve_white_balance(pl::TemperatureWhiteBalance{.kelvin = 3200.0}, meta);
  const auto daylight = pl::resolve_white_balance(pl::TemperatureWhiteBalance{.kelvin = 6500.0}, meta);
  ASSERT_TRUE(tungsten && daylight);
  EXPECT_GT((*tungsten)[2] / (*tungsten)[0], (*daylight)[2] / (*daylight)[0]);
}

TEST(ResolveWhiteBalance, ChromaticityOfD65) {
  const auto [x, y] = pl::chromaticity_from_temperature(6504.0);
  EXPECT_NEAR(x, 0.3127, 0.001);
  EXPECT_NEAR(y, 0.3290, 0.001);
}

TEST(ResolveWhiteBalance, RejectsInvalidSettings) {
  const auto meta = camera_metadata();
  EXPECT_FALSE(pl::resolve_white_balance(pl::ManualWhiteBalance{.red = 0.0F}, meta).has_value());
  EXPECT_FALSE(pl::resolve_white_balance(pl::TemperatureWhiteBalance{.kelvin = 100.0}, meta).has_value());
  EXPECT_FALSE(pl::resolve_white_balance(pl::TemperatureWhiteBalance{.kelvin = 5000.0, .tint = 500.0}, meta));
}

TEST(Develop, RejectsWhiteLevelBelowBlack) {
  rawdev::io::RawImage raw{.metadata = camera_metadata(), .data = uniform_bayer(rggb, 4, 4, {0, 0, 0})};
  raw.metadata.black.common = 1000;
  raw.metadata.white_level = 900;
  const auto result = pl::develop(raw);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code, pl::PipelineErrorCode::InvalidLevels);
}

TEST(Develop, NeutralGreyStaysNeutralThroughTheWholePipeline) {
  auto meta = camera_metadata();
  meta.white_level = 4000;
  meta.white_balance.as_shot = std::array<float, 4>{2.0F, 1.0F, 1.6F, 1.0F};
  meta.orientation = rawdev::io::Orientation::Rotate90CW;
  rawdev::io::RawImage raw{.metadata = meta, .data = uniform_bayer(rggb, 6, 4, {500, 1000, 625})};

  const auto result = pl::develop(raw);
  ASSERT_TRUE(result.has_value()) << result.error().message;
  EXPECT_EQ(result->width(), 4U);  // rotated
  EXPECT_EQ(result->height(), 6U);
  const float expected = pl::srgb_encode(0.25F);
  for (std::size_t c = 0; c < 3; ++c) {
    for (const float v : result->plane_data(c)) {
      EXPECT_NEAR(v, expected, 2e-4F) << "channel " << c;
    }
  }
}

}  // namespace
