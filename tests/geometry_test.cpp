// Tests of the user's geometry in the pipeline: straightening by any angle, crop.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

namespace pl = rawdev::pipeline;

/// width x height image with value 1000 * plane + 10 * row + column.
[[nodiscard]] pl::RgbImage numbered(std::size_t width, std::size_t height) {
  pl::RgbImage image(width, height);
  for (std::size_t c = 0; c < 3; ++c) {
    auto p = image.plane(c);
    for (std::size_t y = 0; y < height; ++y) {
      for (std::size_t x = 0; x < width; ++x) {
        p[y, x] = static_cast<float>((1000 * c) + (10 * y) + x);
      }
    }
  }
  return image;
}

void expect_near_pixels(const pl::RgbImage& a, const pl::RgbImage& b, float tolerance) {
  ASSERT_EQ(a.width(), b.width());
  ASSERT_EQ(a.height(), b.height());
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t i = 0; i < a.plane_data(c).size(); ++i) {
      EXPECT_NEAR(a.plane_data(c)[i], b.plane_data(c)[i], tolerance) << "plane " << c << ", index " << i;
    }
  }
}

// ---------------------------------------------------------------------------
// Straighten
// ---------------------------------------------------------------------------

TEST(Straighten, ZeroDegreesKeepsTheImage) {
  const auto input = numbered(5, 3);
  pl::RgbImage output;
  pl::StraightenStage{}.process(input, output, {.degrees = 0.0});
  expect_near_pixels(output, input, 1e-4F);
}

TEST(Straighten, PositiveAnglesTurnClockwise) {
  // A square turned by 90 degrees fits exactly and must equal the EXIF
  // clockwise rotation, which fixes the direction of small angles too.
  const auto input = numbered(4, 4);
  pl::RgbImage straightened;
  pl::StraightenStage{}.process(input, straightened, {.degrees = 90.0});
  pl::RgbImage rotated;
  pl::OrientationStage{}.process(input, rotated, {.orientation = rawdev::io::Orientation::Rotate90CW});
  expect_near_pixels(straightened, rotated, 1e-3F);
}

TEST(Straighten, CropsToTheLargestRectangleWithoutEmptyCorners) {
  // 6000 x 4000 turned by 10 degrees: scale = min(w / (w cos + h sin), h / (w sin + h cos)).
  const double angle = 10.0 * 3.14159265358979323846 / 180.0;
  const double scale = std::min(6000.0 / ((6000.0 * std::cos(angle)) + (4000.0 * std::sin(angle))),
                                4000.0 / ((6000.0 * std::sin(angle)) + (4000.0 * std::cos(angle))));
  const auto [width, height] = pl::straightened_size(6000, 4000, 10.0);
  EXPECT_EQ(width, static_cast<std::size_t>(6000.0 * scale));
  EXPECT_EQ(height, static_cast<std::size_t>(4000.0 * scale));
  // The aspect ratio stays (within a pixel), and the sign does not matter.
  EXPECT_NEAR(static_cast<double>(width) / static_cast<double>(height), 1.5, 1.0 / 4000.0 * 1.5 + 1e-3);
  EXPECT_EQ(pl::straightened_size(6000, 4000, -10.0), (std::array<std::size_t, 2>{width, height}));
  EXPECT_EQ(pl::straightened_size(6000, 4000, 0.0), (std::array<std::size_t, 2>{6000, 4000}));
}

TEST(Straighten, UniformImageStaysUniform) {
  // Bilinear weights sum to one, so a flat colour has no seams or dark corners.
  pl::RgbImage input(40, 30, 0.25F);
  pl::RgbImage output;
  pl::StraightenStage{}.process(input, output, {.degrees = 7.5});
  for (std::size_t c = 0; c < 3; ++c) {
    for (const float v : output.plane_data(c)) {
      EXPECT_NEAR(v, 0.25F, 1e-6F);
    }
  }
}

// ---------------------------------------------------------------------------
// Crop
// ---------------------------------------------------------------------------

using rawdev::core::Region;

TEST(Crop, FractionsBecomeWholePixels) {
  EXPECT_EQ(pl::crop_region({}, 6000, 4000), (Region{.x = 0, .y = 0, .width = 6000, .height = 4000}));
  EXPECT_EQ(pl::crop_region({.left = 0.25, .top = 0.1, .right = 0.75, .bottom = 0.9}, 6000, 4000),
            (Region{.x = 1500, .y = 400, .width = 3000, .height = 3200}));
  // The same fractions on the preview: the crop scales with the image.
  EXPECT_EQ(pl::crop_region({.left = 0.25, .top = 0.1, .right = 0.75, .bottom = 0.9}, 600, 400),
            (Region{.x = 150, .y = 40, .width = 300, .height = 320}));
}

TEST(Crop, BadRectanglesStayInsideTheImage) {
  // Out of range, swapped edges and an empty rectangle.
  EXPECT_EQ(pl::crop_region({.left = -1.0, .top = -0.5, .right = 2.0, .bottom = 1.5}, 10, 8),
            (Region{.x = 0, .y = 0, .width = 10, .height = 8}));
  EXPECT_EQ(pl::crop_region({.left = 0.8, .top = 0.75, .right = 0.2, .bottom = 0.25}, 10, 8),
            (Region{.x = 2, .y = 2, .width = 6, .height = 4}));
  EXPECT_EQ(pl::crop_region({.left = 1.0, .top = 0.5, .right = 1.0, .bottom = 0.5}, 10, 8),
            (Region{.x = 9, .y = 4, .width = 1, .height = 1}));
}

TEST(Crop, KeepsThePixelsOfTheRegion) {
  // 5 x 3 numbered image, keep columns 1..3 and rows 1..2.
  const auto input = numbered(5, 3);
  pl::RgbImage output;
  pl::CropStage{}.process(input, output, {.crop = {.left = 0.2, .top = 1.0 / 3.0, .right = 0.8, .bottom = 1.0}});
  ASSERT_EQ(output.width(), 3U);
  ASSERT_EQ(output.height(), 2U);
  for (std::size_t c = 0; c < 3; ++c) {
    const auto p = output.plane(c);
    EXPECT_FLOAT_EQ((p[0, 0]), static_cast<float>((1000 * c) + 11));
    EXPECT_FLOAT_EQ((p[1, 2]), static_cast<float>((1000 * c) + 23));
  }
}

// ---------------------------------------------------------------------------
// Settings and the whole pipeline
// ---------------------------------------------------------------------------

using rawdev::io::Orientation;

TEST(GeometryPlan, CombinesTheCameraOrientationWithTheUserGeometry) {
  rawdev::io::RawMetadata meta;
  meta.orientation = Orientation::Rotate90CW;
  EXPECT_TRUE(pl::geometry_plan({}, {}).empty());

  const auto plan = pl::geometry_plan(meta, {.quarter_turns = -1, .straighten_degrees = 80.0, .crop = {.left = 0.5}});
  EXPECT_EQ(plan.orientation, Orientation::Normal);  // the user turned the camera turn back
  ASSERT_TRUE(plan.straighten.has_value());
  EXPECT_DOUBLE_EQ(plan.straighten->degrees, pl::max_straighten_degrees);  // clamped
  ASSERT_TRUE(plan.crop.has_value());
  EXPECT_DOUBLE_EQ(plan.crop->crop.left, 0.5);
}

TEST(GeometryPlan, SameLookIgnoresOnlyTheGeometry) {
  const pl::DevelopSettings base{.exposure_ev = 0.5};
  EXPECT_TRUE(pl::same_look(base, {.exposure_ev = 0.5, .quarter_turns = 3, .crop = {.top = 0.2}}));
  EXPECT_FALSE(pl::same_look(base, {.exposure_ev = 0.7}));
  EXPECT_FALSE(pl::same_look(base, {.white_balance = pl::DaylightWhiteBalance{}, .exposure_ev = 0.5}));
}

/// A flat linear RGB file (no demosaicing) of width x height.
[[nodiscard]] rawdev::io::RawImage flat_raw(std::size_t width, std::size_t height) {
  rawdev::io::RawImage raw;
  raw.metadata.white_level = 4000;
  raw.data = rawdev::io::LinearRgbData{.pixels = rawdev::core::Image<std::uint16_t, 3>(width, height, 1000)};
  return raw;
}

TEST(Develop, AppliesTurnsStraighteningAndCropInOrder) {
  const auto raw = flat_raw(60, 40);
  const pl::DevelopSettings look{.white_balance = pl::ManualWhiteBalance{}};

  auto turned = look;
  turned.quarter_turns = 1;
  const auto a = pl::develop(raw, turned);
  ASSERT_TRUE(a.has_value()) << a.error().message;
  EXPECT_EQ(a->width(), 40U);
  EXPECT_EQ(a->height(), 60U);

  // The crop is taken from the turned and straightened image.
  auto all = turned;
  all.straighten_degrees = 5.0;
  all.crop = {.left = 0.0, .top = 0.0, .right = 0.5, .bottom = 1.0};
  const auto [w, h] = pl::straightened_size(40, 60, 5.0);
  const auto b = pl::develop(raw, all);
  ASSERT_TRUE(b.has_value()) << b.error().message;
  EXPECT_EQ(b->width(), pl::crop_region(all.crop, w, h).width);
  EXPECT_EQ(b->height(), h);
}

}  // namespace
