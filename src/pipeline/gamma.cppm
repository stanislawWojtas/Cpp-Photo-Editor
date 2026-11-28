// Module partition rawdev.pipeline:gamma.
//
// sRGB transfer function as a lookup table computed at compile time.
// std::pow is not constexpr, so the power function is built from
// hand-written constexpr exp/log series. The table holds the encoded value
// at 4096 evenly spaced linear inputs; encode() interpolates linearly between
// entries (maximum error below 2e-5, well under one 16-bit step at the top
// of the curve and far below one 8-bit step).

module;

#include <array>
#include <cstddef>

export module rawdev.pipeline:gamma;

export namespace rawdev::pipeline {

namespace cmath {

inline constexpr double ln2 = 0.69314718055994530942;

/// e^x for moderate |x|, by range reduction to |r| <= ln2/2 and a Taylor series.
[[nodiscard]] constexpr double exp(double x) noexcept {
  int k = 0;
  while (x > ln2 / 2) {
    x -= ln2;
    ++k;
  }
  while (x < -ln2 / 2) {
    x += ln2;
    --k;
  }
  double term = 1.0;
  double sum = 1.0;
  for (int n = 1; n < 20; ++n) {
    term *= x / n;
    sum += term;
  }
  for (; k > 0; --k) {
    sum *= 2.0;
  }
  for (; k < 0; ++k) {
    sum /= 2.0;
  }
  return sum;
}

/// Natural logarithm for x > 0: x = m * 2^e with m in [0.75, 1.5), then
/// ln(m) = 2 * atanh((m - 1) / (m + 1)) as a series.
[[nodiscard]] constexpr double log(double x) noexcept {
  int e = 0;
  while (x >= 1.5) {
    x /= 2.0;
    ++e;
  }
  while (x < 0.75) {
    x *= 2.0;
    --e;
  }
  const double z = (x - 1.0) / (x + 1.0);
  const double z2 = z * z;
  double term = z;
  double sum = 0.0;
  for (int n = 1; n < 40; n += 2) {
    sum += term / n;
    term *= z2;
  }
  return (2.0 * sum) + (e * ln2);
}

[[nodiscard]] constexpr double pow(double base, double exponent) noexcept {
  return base <= 0.0 ? 0.0 : exp(exponent * log(base));
}

}  // namespace cmath

/// Exact sRGB encoding (IEC 61966-2-1) of a linear value in [0, 1].
[[nodiscard]] constexpr double srgb_encode_exact(double linear) noexcept {
  if (linear <= 0.0) {
    return 0.0;
  }
  if (linear >= 1.0) {
    return 1.0;
  }
  return linear <= 0.0031308 ? 12.92 * linear : (1.055 * cmath::pow(linear, 1.0 / 2.4)) - 0.055;
}

/// Exact sRGB decoding (encoded value in [0, 1] -> linear).
[[nodiscard]] constexpr double srgb_decode_exact(double encoded) noexcept {
  if (encoded <= 0.0) {
    return 0.0;
  }
  if (encoded >= 1.0) {
    return 1.0;
  }
  return encoded <= 0.04045 ? encoded / 12.92 : cmath::pow((encoded + 0.055) / 1.055, 2.4);
}

inline constexpr std::size_t gamma_lut_intervals = 4096;

using GammaLut = std::array<float, gamma_lut_intervals + 1>;

[[nodiscard]] constexpr GammaLut make_srgb_lut() noexcept {
  GammaLut lut{};
  for (std::size_t i = 0; i <= gamma_lut_intervals; ++i) {
    lut[i] = static_cast<float>(srgb_encode_exact(static_cast<double>(i) / gamma_lut_intervals));
  }
  return lut;
}

/// The table, built by the compiler.
inline constexpr GammaLut srgb_lut = make_srgb_lut();

/// Linear [0, 1] -> sRGB encoded [0, 1] through the table; input is clamped.
[[nodiscard]] constexpr float srgb_encode(float linear) noexcept {
  if (!(linear > 0.0F)) {  // also maps NaN to 0
    return 0.0F;
  }
  if (linear >= 1.0F) {
    return 1.0F;
  }
  const float position = linear * static_cast<float>(gamma_lut_intervals);
  const auto index = static_cast<std::size_t>(position);
  const float fraction = position - static_cast<float>(index);
  return srgb_lut[index] + (fraction * (srgb_lut[index + 1] - srgb_lut[index]));
}

}  // namespace rawdev::pipeline
