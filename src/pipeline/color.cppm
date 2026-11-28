// Module partition rawdev.pipeline:color.
//
// Colour space constants of the pipeline. The working space is linear
// Rec.2020 (wide gamut, so saturated colours from the sensor are not clipped
// before the final conversion); the output is sRGB. All fixed matrices are
// computed at compile time from the primaries' RGB -> XYZ matrices.

module;

#include <array>

export module rawdev.pipeline:color;

import rawdev.core;

export namespace rawdev::pipeline {

/// Linear sRGB (D65) -> CIE XYZ, IEC 61966-2-1.
inline constexpr core::Matrix3 srgb_to_xyz{
    {{0.4124564, 0.3575761, 0.1804375}, {0.2126729, 0.7151522, 0.0721750}, {0.0193339, 0.1191920, 0.9503041}}};

/// Linear Rec.2020 (D65) -> CIE XYZ, ITU-R BT.2020.
inline constexpr core::Matrix3 rec2020_to_xyz{
    {{0.6369580, 0.1446169, 0.1688810}, {0.2627002, 0.6779981, 0.0593017}, {0.0000000, 0.0280727, 1.0609851}}};

inline constexpr core::Matrix3 xyz_to_srgb = *core::invert(srgb_to_xyz);
inline constexpr core::Matrix3 xyz_to_rec2020 = *core::invert(rec2020_to_xyz);

/// Working space -> output space, both linear.
inline constexpr core::Matrix3 rec2020_to_srgb = core::multiply(xyz_to_srgb, rec2020_to_xyz);
inline constexpr core::Matrix3 srgb_to_rec2020 = core::multiply(xyz_to_rec2020, srgb_to_xyz);

/// CIE XYZ of the D65 white point (Y = 1).
inline constexpr std::array<double, 3> d65_white{0.95047, 1.0, 1.08883};

[[nodiscard]] constexpr std::array<double, 3> apply(const core::Matrix3& m, const std::array<double, 3>& v) noexcept {
  return {(m[0][0] * v[0]) + (m[0][1] * v[1]) + (m[0][2] * v[2]),
          (m[1][0] * v[0]) + (m[1][1] * v[1]) + (m[1][2] * v[2]),
          (m[2][0] * v[0]) + (m[2][1] * v[1]) + (m[2][2] * v[2])};
}

}  // namespace rawdev::pipeline
