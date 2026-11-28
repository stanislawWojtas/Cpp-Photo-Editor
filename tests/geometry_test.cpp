// Tests of the user's geometry in the pipeline: straightening by any angle.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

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

}  // namespace
