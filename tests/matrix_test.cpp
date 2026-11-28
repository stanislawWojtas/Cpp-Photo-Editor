// Tests of the constexpr 3x3 matrix helpers of rawdev.core.

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>

import rawdev.core;

namespace {

using rawdev::core::Matrix3;

constexpr Matrix3 sample{{{0.6722, -0.0635, -0.0963}, {-0.4287, 1.2460, 0.2028}, {-0.0908, 0.2162, 0.5668}}};

static_assert(rawdev::core::determinant(rawdev::core::identity3()) == 1.0);
static_assert(rawdev::core::invert(Matrix3{}) == std::nullopt, "zero matrix is singular");
static_assert(rawdev::core::invert(rawdev::core::identity3()).has_value(), "usable at compile time");

void expect_near(const Matrix3& actual, const Matrix3& expected, double tolerance) {
  for (std::size_t row = 0; row < 3; ++row) {
    for (std::size_t col = 0; col < 3; ++col) {
      EXPECT_NEAR(actual[row][col], expected[row][col], tolerance) << "at [" << row << "][" << col << "]";
    }
  }
}

TEST(Matrix3, InverseTimesMatrixIsIdentity) {
  const auto inverse = rawdev::core::invert(sample);
  ASSERT_TRUE(inverse.has_value());
  expect_near(rawdev::core::multiply(*inverse, sample), rawdev::core::identity3(), 1e-12);
  expect_near(rawdev::core::multiply(sample, *inverse), rawdev::core::identity3(), 1e-12);
}

TEST(Matrix3, InverseOfDiagonal) {
  constexpr Matrix3 diagonal{{{2.0, 0.0, 0.0}, {0.0, 4.0, 0.0}, {0.0, 0.0, 0.5}}};
  const auto inverse = rawdev::core::invert(diagonal);
  ASSERT_TRUE(inverse.has_value());
  expect_near(*inverse, Matrix3{{{0.5, 0.0, 0.0}, {0.0, 0.25, 0.0}, {0.0, 0.0, 2.0}}}, 1e-15);
}

TEST(Matrix3, SingularMatrixHasNoInverse) {
  constexpr Matrix3 rank_two{{{1.0, 2.0, 3.0}, {2.0, 4.0, 6.0}, {0.0, 1.0, 1.0}}};
  EXPECT_FALSE(rawdev::core::invert(rank_two).has_value());
}

}  // namespace
