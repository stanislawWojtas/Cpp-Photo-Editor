// Tone tools of rawdev.pipeline (stage 6): monotone tone curve, highlight
// recovery and roll-off, saturation, automatic exposure.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

module rawdev.pipeline;

import rawdev.core;

namespace rawdev::pipeline {

namespace {

constexpr std::size_t curve_intervals = 1024;

/// Rec.2020 luminance weights (also used for the encoded-value histogram;
/// the exact weights do not matter much there).
constexpr std::array<float, 3> luma{0.2627F, 0.6780F, 0.0593F};

}  // namespace

ToneCurve ToneCurve::from_points(std::span<const std::array<float, 2>> points) {
  ToneCurve curve;
  const std::size_t n = points.size();
  if (n < 2) {
    return curve;
  }
  const bool identity = std::ranges::all_of(points, [](const auto& p) { return p[0] == p[1]; });
  if (identity) {
    return curve;
  }

  // Fritsch-Carlson tangents: secant slopes, averaged inside, then limited so
  // that every segment stays monotone.
  std::vector<double> secant(n - 1);
  for (std::size_t k = 0; k + 1 < n; ++k) {
    secant[k] = (points[k + 1][1] - points[k][1]) / static_cast<double>(points[k + 1][0] - points[k][0]);
  }
  std::vector<double> tangent(n);
  tangent[0] = secant[0];
  tangent[n - 1] = secant[n - 2];
  for (std::size_t k = 1; k + 1 < n; ++k) {
    tangent[k] = secant[k - 1] * secant[k] <= 0.0 ? 0.0 : (secant[k - 1] + secant[k]) / 2.0;
  }
  for (std::size_t k = 0; k + 1 < n; ++k) {
    if (secant[k] == 0.0) {
      tangent[k] = 0.0;
      tangent[k + 1] = 0.0;
      continue;
    }
    const double a = tangent[k] / secant[k];
    const double b = tangent[k + 1] / secant[k];
    const double length = (a * a) + (b * b);
    if (length > 9.0) {
      const double t = 3.0 / std::sqrt(length);
      tangent[k] = t * a * secant[k];
      tangent[k + 1] = t * b * secant[k];
    }
  }

  // Hermite evaluation into the table.
  curve.lut_.resize(curve_intervals + 1);
  std::size_t segment = 0;
  for (std::size_t i = 0; i <= curve_intervals; ++i) {
    const double x = static_cast<double>(i) / curve_intervals;
    while (segment + 2 < n && x > points[segment + 1][0]) {
      ++segment;
    }
    const double x0 = points[segment][0];
    const double x1 = points[segment + 1][0];
    const double h = x1 - x0;
    const double t = std::clamp((x - x0) / h, 0.0, 1.0);
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double y = (((2 * t3) - (3 * t2) + 1) * points[segment][1]) + ((t3 - (2 * t2) + t) * h * tangent[segment]) +
                     (((-2 * t3) + (3 * t2)) * points[segment + 1][1]) + ((t3 - t2) * h * tangent[segment + 1]);
    curve.lut_[i] = static_cast<float>(std::clamp(y, 0.0, 1.0));
  }
  return curve;
}

ToneCurve ToneCurve::shadows_highlights(float shadows, float highlights) {
  const float s = std::clamp(shadows, -1.0F, 1.0F);
  const float h = std::clamp(highlights, -1.0F, 1.0F);
  const std::array<std::array<float, 2>, 4> points{
      {{0.0F, 0.0F}, {0.25F, 0.25F + (0.12F * s)}, {0.75F, 0.75F + (0.12F * h)}, {1.0F, 1.0F}}};
  return from_points(points);
}

float ToneCurve::operator()(float x) const noexcept {
  const float clamped = std::clamp(x, 0.0F, 1.0F);
  if (lut_.empty()) {
    return clamped;
  }
  const float position = clamped * static_cast<float>(curve_intervals);
  const auto index = std::min(static_cast<std::size_t>(position), curve_intervals - 1);
  const float fraction = position - static_cast<float>(index);
  return lut_[index] + (fraction * (lut_[index + 1] - lut_[index]));
}

std::array<float, 3> recover_highlight(std::array<float, 3> rgb, std::array<bool, 3> clipped) noexcept {
  float unclipped_max = -1.0F;
  float overall_max = 0.0F;
  for (std::size_t c = 0; c < 3; ++c) {
    overall_max = std::max(overall_max, rgb[c]);
    if (!clipped[c]) {
      unclipped_max = std::max(unclipped_max, rgb[c]);
    }
  }
  // All channels clipped: nothing to rebuild from, make it a neutral white.
  const float floor = unclipped_max < 0.0F ? overall_max : unclipped_max;
  for (std::size_t c = 0; c < 3; ++c) {
    if (clipped[c]) {
      rgb[c] = std::max(rgb[c], floor);
    }
  }
  return rgb;
}

float highlight_shoulder(float x) noexcept {
  constexpr float knee = 0.8F;
  constexpr float range = 1.0F - knee;
  if (x <= knee) {
    return x;
  }
  return knee + (range * (1.0F - std::exp(-(x - knee) / range)));
}

std::array<float, 3> saturate(std::array<float, 3> rgb, float s) noexcept {
  const float y = (luma[0] * rgb[0]) + (luma[1] * rgb[1]) + (luma[2] * rgb[2]);
  for (float& v : rgb) {
    v = y + (s * (v - y));
  }
  return rgb;
}

double auto_exposure_delta(const RgbImage& encoded) {
  std::array<std::size_t, 256> bins{};
  const std::size_t n = encoded.plane_size();
  if (n == 0) {
    return 0.0;
  }
  const auto r = encoded.plane_data(0);
  const auto g = encoded.plane_data(1);
  const auto b = encoded.plane_data(2);
  for (std::size_t i = 0; i < n; ++i) {
    const float y = (luma[0] * r[i]) + (luma[1] * g[i]) + (luma[2] * b[i]);
    ++bins[static_cast<std::size_t>(std::clamp(y, 0.0F, 1.0F) * 255.0F + 0.5F)];
  }
  // Median bin.
  std::size_t seen = 0;
  std::size_t median = 0;
  for (; median < bins.size(); ++median) {
    seen += bins[median];
    if (2 * seen >= n) {
      break;
    }
  }
  const double linear = srgb_decode_exact(static_cast<double>(median) / 255.0);
  if (linear <= 1e-4) {
    return 5.0;  // essentially black: brighten as far as the slider goes
  }
  return std::clamp(std::log2(0.18 / linear), -5.0, 5.0);
}

}  // namespace rawdev::pipeline
