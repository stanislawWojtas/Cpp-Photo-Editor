// Implementation unit of rawdev.pipeline: the user's geometry after the
// orientation (straightening by any angle, crop) and its plan.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
// MSVC needs std::variant's operator== declared in this unit, or the
// defaulted DevelopSettings == (white_balance is a variant) is deleted here.
#include <variant>

module rawdev.pipeline;

import rawdev.core;
import rawdev.io;

namespace rawdev::pipeline {

namespace {

[[nodiscard]] double radians(double degrees) noexcept {
  return degrees * std::numbers::pi / 180.0;
}

}  // namespace

// ---------------------------------------------------------------------------
// Plan
// ---------------------------------------------------------------------------

bool same_look(const DevelopSettings& a, const DevelopSettings& b) noexcept {
  DevelopSettings without_geometry = b;
  without_geometry.quarter_turns = a.quarter_turns;
  without_geometry.straighten_degrees = a.straighten_degrees;
  without_geometry.crop = a.crop;
  return a == without_geometry;
}

GeometryPlan geometry_plan(const io::RawMetadata& metadata, const DevelopSettings& settings) noexcept {
  GeometryPlan plan{.orientation = rotate_orientation(metadata.orientation, settings.quarter_turns)};
  const double degrees = std::clamp(settings.straighten_degrees, -max_straighten_degrees, max_straighten_degrees);
  if (degrees != 0.0) {
    plan.straighten = StraightenParams{.degrees = degrees};
  }
  if (settings.crop != CropRect{}) {
    plan.crop = CropParams{.crop = settings.crop};
  }
  return plan;
}

// ---------------------------------------------------------------------------
// Straighten
// ---------------------------------------------------------------------------

std::array<std::size_t, 2> straightened_size(std::size_t width, std::size_t height, double degrees) noexcept {
  const double angle = radians(degrees);
  const double c = std::abs(std::cos(angle));
  const double s = std::abs(std::sin(angle));
  const auto w = static_cast<double>(width);
  const auto h = static_cast<double>(height);
  // Scale of the centred rectangle w x h whose corners, turned back by the
  // angle, still lie inside the image: |x'| <= w/2 and |y'| <= h/2.
  double scale = 1.0;
  if ((w * c) + (h * s) > 0.0) {
    scale = std::min(scale, w / ((w * c) + (h * s)));
  }
  if ((w * s) + (h * c) > 0.0) {
    scale = std::min(scale, h / ((w * s) + (h * c)));
  }
  // The epsilon keeps 0 and 90 degrees exact despite cos(pi/2) != 0.
  const auto side = [scale](double length) {
    return std::max<std::size_t>(1, static_cast<std::size_t>(std::floor((length * scale) + 1e-6)));
  };
  return {side(w), side(h)};
}

void StraightenStage::prepare(const Input& in, Output& out, const Params& params) const {
  const auto [width, height] = straightened_size(in.width(), in.height(), params.degrees);
  out = RgbImage(width, height);
}

core::Region StraightenStage::output_region(const Input& in, const Params& params) const {
  const auto [width, height] = straightened_size(in.width(), in.height(), params.degrees);
  return core::full_region(width, height);
}

void StraightenStage::process_region(const Input& in, Output& out, const Params& params,
                                     const core::Region& region) const {
  const double angle = radians(params.degrees);
  const double cos_a = std::cos(angle);
  const double sin_a = std::sin(angle);
  const double in_cx = (static_cast<double>(in.width()) / 2.0) - 0.5;
  const double in_cy = (static_cast<double>(in.height()) / 2.0) - 0.5;
  const double out_cx = static_cast<double>(out.width()) / 2.0;
  const double out_cy = static_cast<double>(out.height()) / 2.0;
  const double max_x = static_cast<double>(in.width() - 1);
  const double max_y = static_cast<double>(in.height() - 1);
  const std::array source{in.plane(0), in.plane(1), in.plane(2)};
  const std::array target{out.plane(0), out.plane(1), out.plane(2)};

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    const double v = static_cast<double>(y) + 0.5 - out_cy;
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const double u = static_cast<double>(x) + 0.5 - out_cx;
      // The output is the input turned clockwise (y points down): turning the
      // output point back gives the source point.
      const double sx = std::clamp((u * cos_a) + (v * sin_a) + in_cx, 0.0, max_x);
      const double sy = std::clamp((-u * sin_a) + (v * cos_a) + in_cy, 0.0, max_y);
      const auto x0 = static_cast<std::size_t>(sx);
      const auto y0 = static_cast<std::size_t>(sy);
      const std::size_t x1 = std::min(x0 + 1, in.width() - 1);
      const std::size_t y1 = std::min(y0 + 1, in.height() - 1);
      const auto fx = static_cast<float>(sx - static_cast<double>(x0));
      const auto fy = static_cast<float>(sy - static_cast<double>(y0));
      for (std::size_t c = 0; c < 3; ++c) {
        const auto& s = source[c];
        const float top = s[y0, x0] + ((s[y0, x1] - s[y0, x0]) * fx);
        const float bottom = s[y1, x0] + ((s[y1, x1] - s[y1, x0]) * fx);
        target[c][y, x] = top + ((bottom - top) * fy);
      }
    }
  }
}

void StraightenStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Crop
// ---------------------------------------------------------------------------

namespace {

/// [from, to) of a side of `length` pixels for the fractions a and b.
[[nodiscard]] std::array<std::size_t, 2> crop_span(double a, double b, std::size_t length) noexcept {
  const double low = std::clamp(std::min(a, b), 0.0, 1.0);
  const double high = std::clamp(std::max(a, b), 0.0, 1.0);
  const auto n = static_cast<double>(length);
  const auto from = std::min(static_cast<std::size_t>(std::lround(low * n)), length - 1);
  const auto to = std::clamp(static_cast<std::size_t>(std::lround(high * n)), from + 1, length);
  return {from, to};
}

}  // namespace

core::Region crop_region(const CropRect& crop, std::size_t width, std::size_t height) noexcept {
  if (width == 0 || height == 0) {
    return {};
  }
  const auto [left, right] = crop_span(crop.left, crop.right, width);
  const auto [top, bottom] = crop_span(crop.top, crop.bottom, height);
  return core::Region{.x = left, .y = top, .width = right - left, .height = bottom - top};
}

void CropStage::prepare(const Input& in, Output& out, const Params& params) const {
  const core::Region kept = crop_region(params.crop, in.width(), in.height());
  out = RgbImage(kept.width, kept.height);
}

core::Region CropStage::output_region(const Input& in, const Params& params) const {
  const core::Region kept = crop_region(params.crop, in.width(), in.height());
  return core::full_region(kept.width, kept.height);
}

void CropStage::process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const {
  const core::Region kept = crop_region(params.crop, in.width(), in.height());
  for (std::size_t c = 0; c < 3; ++c) {
    const auto source = in.plane(c);
    auto target = out.plane(c);
    for (std::size_t y = region.y; y < region.bottom(); ++y) {
      for (std::size_t x = region.x; x < region.right(); ++x) {
        target[y, x] = source[kept.y + y, kept.x + x];
      }
    }
  }
}

void CropStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

}  // namespace rawdev::pipeline
