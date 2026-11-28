// Module partition rawdev.core:matrix.
//
// Small fixed-size 3x3 matrix used for colour space conversions
// (camera <-> XYZ <-> sRGB). Everything is constexpr so that constant
// matrices (e.g. XYZ -> sRGB) can be computed at compile time.

module;

#include <array>
#include <cstddef>
#include <optional>

export module rawdev.core:matrix;

export namespace rawdev::core {

/// Row-major 3x3 matrix: m[row][column].
using Matrix3 = std::array<std::array<double, 3>, 3>;

[[nodiscard]] constexpr Matrix3 identity3() noexcept {
  return Matrix3{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
}

[[nodiscard]] constexpr double determinant(const Matrix3& m) noexcept {
  return (m[0][0] * ((m[1][1] * m[2][2]) - (m[1][2] * m[2][1]))) -
         (m[0][1] * ((m[1][0] * m[2][2]) - (m[1][2] * m[2][0]))) +
         (m[0][2] * ((m[1][0] * m[2][1]) - (m[1][1] * m[2][0])));
}

[[nodiscard]] constexpr Matrix3 multiply(const Matrix3& a, const Matrix3& b) noexcept {
  Matrix3 result{};
  for (std::size_t row = 0; row < 3; ++row) {
    for (std::size_t col = 0; col < 3; ++col) {
      double sum = 0.0;
      for (std::size_t k = 0; k < 3; ++k) {
        sum += a[row][k] * b[k][col];
      }
      result[row][col] = sum;
    }
  }
  return result;
}

/// Inverse via the adjugate matrix, or std::nullopt when the matrix is
/// singular (|det| below epsilon), e.g. an all-zero matrix from a file
/// without colour data.
[[nodiscard]] constexpr std::optional<Matrix3> invert(const Matrix3& m, double epsilon = 1e-12) noexcept {
  const double det = determinant(m);
  if (det < epsilon && det > -epsilon) {
    return std::nullopt;
  }
  const double inv = 1.0 / det;
  Matrix3 r{};
  r[0][0] = ((m[1][1] * m[2][2]) - (m[1][2] * m[2][1])) * inv;
  r[0][1] = ((m[0][2] * m[2][1]) - (m[0][1] * m[2][2])) * inv;
  r[0][2] = ((m[0][1] * m[1][2]) - (m[0][2] * m[1][1])) * inv;
  r[1][0] = ((m[1][2] * m[2][0]) - (m[1][0] * m[2][2])) * inv;
  r[1][1] = ((m[0][0] * m[2][2]) - (m[0][2] * m[2][0])) * inv;
  r[1][2] = ((m[0][2] * m[1][0]) - (m[0][0] * m[1][2])) * inv;
  r[2][0] = ((m[1][0] * m[2][1]) - (m[1][1] * m[2][0])) * inv;
  r[2][1] = ((m[0][1] * m[2][0]) - (m[0][0] * m[2][1])) * inv;
  r[2][2] = ((m[0][0] * m[1][1]) - (m[0][1] * m[1][0])) * inv;
  return r;
}

}  // namespace rawdev::core
