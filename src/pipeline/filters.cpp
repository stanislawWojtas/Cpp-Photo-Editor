// Neighbourhood filters of rawdev.pipeline (stage 6): separable Gaussian,
// unsharp mask, bilateral, hot-pixel median.
//
// Like the other tileable stages, process_region() writes only its region
// and reads up to radius(params) pixels around it from the whole input, with
// coordinates clamped at the image border (never at the tile border), so
// tiles join without seams.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <variant>
#include <vector>

module rawdev.pipeline;

import rawdev.core;

namespace rawdev::pipeline {

namespace {

[[nodiscard]] std::size_t clamp_index(std::ptrdiff_t i, std::size_t size) noexcept {
  if (i < 0) {
    return 0;
  }
  return std::min(static_cast<std::size_t>(i), size - 1);
}

[[nodiscard]] std::vector<float> gaussian_kernel(float sigma, std::size_t radius) {
  std::vector<float> kernel((2 * radius) + 1);
  float sum = 0.0F;
  for (std::size_t i = 0; i < kernel.size(); ++i) {
    const float d = static_cast<float>(i) - static_cast<float>(radius);
    kernel[i] = std::exp(-(d * d) / (2.0F * sigma * sigma));
    sum += kernel[i];
  }
  for (float& k : kernel) {
    k /= sum;
  }
  return kernel;
}

[[nodiscard]] std::size_t gaussian_radius(float sigma) noexcept {
  return sigma <= 0.0F ? 0 : static_cast<std::size_t>(std::ceil(3.0F * sigma));
}

/// Gaussian blur of `region` of one plane into `out` (region-sized, row-major).
void blur_plane_region(RgbImage::ConstPlaneView source, const core::Region& region, float sigma,
                       std::vector<float>& out) {
  const std::size_t width = source.extent(1);
  const std::size_t height = source.extent(0);
  const std::size_t r = gaussian_radius(sigma);
  out.assign(region.area(), 0.0F);
  if (r == 0) {
    for (std::size_t y = 0; y < region.height; ++y) {
      for (std::size_t x = 0; x < region.width; ++x) {
        out[(y * region.width) + x] = source[region.y + y, region.x + x];
      }
    }
    return;
  }
  const auto kernel = gaussian_kernel(sigma, r);

  // Horizontal pass over the region's columns for every row the vertical
  // pass will read (region rows +- r, clamped).
  const std::size_t rows = region.height + (2 * r);
  std::vector<float> horizontal(rows * region.width);
  for (std::size_t row = 0; row < rows; ++row) {
    const std::size_t sy =
        clamp_index(static_cast<std::ptrdiff_t>(region.y + row) - static_cast<std::ptrdiff_t>(r), height);
    for (std::size_t x = 0; x < region.width; ++x) {
      float sum = 0.0F;
      for (std::size_t k = 0; k < kernel.size(); ++k) {
        const std::size_t sx =
            clamp_index(static_cast<std::ptrdiff_t>(region.x + x + k) - static_cast<std::ptrdiff_t>(r), width);
        sum += kernel[k] * source[sy, sx];
      }
      horizontal[(row * region.width) + x] = sum;
    }
  }
  // Vertical pass.
  for (std::size_t y = 0; y < region.height; ++y) {
    for (std::size_t x = 0; x < region.width; ++x) {
      float sum = 0.0F;
      for (std::size_t k = 0; k < kernel.size(); ++k) {
        sum += kernel[k] * horizontal[((y + k) * region.width) + x];
      }
      out[(y * region.width) + x] = sum;
    }
  }
}

[[nodiscard]] core::Region whole(const RgbImage& image) noexcept {
  return core::full_region(image.width(), image.height());
}

}  // namespace

// ---------------------------------------------------------------------------
// Gaussian blur
// ---------------------------------------------------------------------------

std::size_t GaussianBlurStage::radius(const Params& params) noexcept {
  return gaussian_radius(params.sigma);
}

void GaussianBlurStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  out = RgbImage(in.width(), in.height());
}

core::Region GaussianBlurStage::output_region(const Input& in, const Params& /*params*/) const {
  return whole(in);
}

void GaussianBlurStage::process_region(const Input& in, Output& out, const Params& params,
                                       const core::Region& region) const {
  std::vector<float> blurred;
  for (std::size_t c = 0; c < 3; ++c) {
    blur_plane_region(in.plane(c), region, params.sigma, blurred);
    auto target = out.plane(c);
    for (std::size_t y = 0; y < region.height; ++y) {
      for (std::size_t x = 0; x < region.width; ++x) {
        target[region.y + y, region.x + x] = blurred[(y * region.width) + x];
      }
    }
  }
}

void GaussianBlurStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Unsharp mask
// ---------------------------------------------------------------------------

std::size_t UnsharpMaskStage::radius(const Params& params) noexcept {
  return gaussian_radius(params.sigma);
}

void UnsharpMaskStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  out = RgbImage(in.width(), in.height());
}

core::Region UnsharpMaskStage::output_region(const Input& in, const Params& /*params*/) const {
  return whole(in);
}

void UnsharpMaskStage::process_region(const Input& in, Output& out, const Params& params,
                                      const core::Region& region) const {
  std::vector<float> blurred;
  for (std::size_t c = 0; c < 3; ++c) {
    blur_plane_region(in.plane(c), region, params.sigma, blurred);
    const auto source = in.plane(c);
    auto target = out.plane(c);
    for (std::size_t y = 0; y < region.height; ++y) {
      for (std::size_t x = 0; x < region.width; ++x) {
        const float v = source[region.y + y, region.x + x];
        const float detail = v - blurred[(y * region.width) + x];
        target[region.y + y, region.x + x] = std::clamp(v + (params.amount * detail), 0.0F, 1.0F);
      }
    }
  }
}

void UnsharpMaskStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Bilateral
// ---------------------------------------------------------------------------

std::size_t BilateralStage::radius(const Params& params) noexcept {
  return params.sigma_spatial <= 0.0F ? 0 : static_cast<std::size_t>(std::ceil(2.0F * params.sigma_spatial));
}

void BilateralStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  out = RgbImage(in.width(), in.height());
}

core::Region BilateralStage::output_region(const Input& in, const Params& /*params*/) const {
  return whole(in);
}

void BilateralStage::process_region(const Input& in, Output& out, const Params& params,
                                    const core::Region& region) const {
  const std::size_t width = in.width();
  const std::size_t height = in.height();
  const auto r = static_cast<std::ptrdiff_t>(radius(params));
  const std::size_t side = (2 * static_cast<std::size_t>(r)) + 1;
  std::vector<float> spatial(side * side);
  for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
    for (std::ptrdiff_t dx = -r; dx <= r; ++dx) {
      const auto d2 = static_cast<float>((dx * dx) + (dy * dy));
      spatial[(static_cast<std::size_t>(dy + r) * side) + static_cast<std::size_t>(dx + r)] =
          std::exp(-d2 / (2.0F * params.sigma_spatial * params.sigma_spatial));
    }
  }
  const float range_scale = -1.0F / (2.0F * params.sigma_range * params.sigma_range);
  const auto red = in.plane(0);
  const auto green = in.plane(1);
  const auto blue = in.plane(2);
  const auto luma = [&](std::size_t y, std::size_t x) {
    return (0.2126F * red[y, x]) + (0.7152F * green[y, x]) + (0.0722F * blue[y, x]);
  };
  std::array<RgbImage::PlaneView, 3> targets{out.plane(0), out.plane(1), out.plane(2)};

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const float centre = luma(y, x);
      std::array<float, 3> sum{};
      float weights = 0.0F;
      for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
        const std::size_t sy = clamp_index(static_cast<std::ptrdiff_t>(y) + dy, height);
        for (std::ptrdiff_t dx = -r; dx <= r; ++dx) {
          const std::size_t sx = clamp_index(static_cast<std::ptrdiff_t>(x) + dx, width);
          const float diff = luma(sy, sx) - centre;
          const float w = spatial[(static_cast<std::size_t>(dy + r) * side) + static_cast<std::size_t>(dx + r)] *
                          std::exp(diff * diff * range_scale);
          sum[0] += w * red[sy, sx];
          sum[1] += w * green[sy, sx];
          sum[2] += w * blue[sy, sx];
          weights += w;
        }
      }
      for (std::size_t c = 0; c < 3; ++c) {
        targets[c][y, x] = sum[c] / weights;
      }
    }
  }
}

void BilateralStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Hot pixels
// ---------------------------------------------------------------------------

namespace {

/// The value of photosite v given its same-colour neighbours: the median of
/// the neighbours when v is hot, v itself otherwise.
[[nodiscard]] float unless_hot(float v, std::span<float> neighbours, const HotPixelParams& params) {
  if (neighbours.empty()) {
    return v;
  }
  const float brightest = *std::ranges::max_element(neighbours);
  // Hot: at least twice as bright as every same-colour neighbour and
  // clearly above them. Real detail (edges, small highlights) almost
  // always has a similar neighbour within 2 pixels.
  if (v > 2.0F * brightest && v > brightest + params.threshold) {
    const auto middle = neighbours.begin() + static_cast<std::ptrdiff_t>(neighbours.size() / 2);
    std::ranges::nth_element(neighbours, middle);
    return *middle;
  }
  return v;
}

[[nodiscard]] bool same_filter(io::CfaColor a, io::CfaColor b) noexcept {
  const auto plain = [](io::CfaColor c) { return c == io::CfaColor::Green2 ? io::CfaColor::Green : c; };
  return plain(a) == plain(b);
}

/// Tiles other than 2 x 2 (X-Trans): the neighbours are every photosite of
/// the same colour in the 5 x 5 window (X-Trans greens touch each other, its
/// reds and blues are 1-2 pixels apart).
void remove_hot_pixels_tile(const BayerFrame& frame, core::Image<float, 1>& out, const HotPixelParams& params,
                            const core::Region& region) {
  const auto source = frame.mosaic.plane(0);
  auto target = out.plane(0);
  const std::size_t width = frame.mosaic.width();
  const std::size_t height = frame.mosaic.height();
  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const io::CfaColor own = frame.cfa.at(y, x);
      std::array<float, 24> neighbours{};
      std::size_t count = 0;
      const std::size_t y1 = std::min(y + 2, height - 1);
      const std::size_t x1 = std::min(x + 2, width - 1);
      for (std::size_t ny = y > 2 ? y - 2 : 0; ny <= y1; ++ny) {
        for (std::size_t nx = x > 2 ? x - 2 : 0; nx <= x1; ++nx) {
          if ((ny != y || nx != x) && same_filter(frame.cfa.at(ny, nx), own)) {
            neighbours[count++] = source[ny, nx];
          }
        }
      }
      target[y, x] = unless_hot(source[y, x], std::span<float>{neighbours}.first(count), params);
    }
  }
}

}  // namespace

void HotPixelStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  if (const auto* bayer = std::get_if<BayerFrame>(&in)) {
    out = BayerFrame{.mosaic = core::Image<float, 1>(bayer->mosaic.width(), bayer->mosaic.height()), .cfa = bayer->cfa};
  } else {
    const auto& rgb = std::get<RgbImage>(in);
    out = RgbImage(rgb.width(), rgb.height());
  }
}

core::Region HotPixelStage::output_region(const Input& in, const Params& /*params*/) const {
  if (const auto* bayer = std::get_if<BayerFrame>(&in)) {
    return core::full_region(bayer->mosaic.width(), bayer->mosaic.height());
  }
  return whole(std::get<RgbImage>(in));
}

void HotPixelStage::process_region(const Input& in, Output& out, const Params& params,
                                   const core::Region& region) const {
  if (const auto* rgb = std::get_if<RgbImage>(&in)) {
    auto& target = std::get<RgbImage>(out);
    for (std::size_t c = 0; c < 3; ++c) {
      const auto source = rgb->plane(c);
      auto plane = target.plane(c);
      for (std::size_t y = region.y; y < region.bottom(); ++y) {
        for (std::size_t x = region.x; x < region.right(); ++x) {
          plane[y, x] = source[y, x];
        }
      }
    }
    return;
  }

  const auto& frame = std::get<BayerFrame>(in);
  if (!frame.cfa.is_bayer()) {
    remove_hot_pixels_tile(frame, std::get<BayerFrame>(out).mosaic, params, region);
    return;
  }
  const auto& mosaic = frame.mosaic;
  const auto source = mosaic.plane(0);
  auto target = std::get<BayerFrame>(out).mosaic.plane(0);
  const std::size_t width = mosaic.width();
  const std::size_t height = mosaic.height();
  constexpr std::array<std::array<std::ptrdiff_t, 2>, 8> offsets{
      {{-2, -2}, {-2, 0}, {-2, 2}, {0, -2}, {0, 2}, {2, -2}, {2, 0}, {2, 2}}};

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      std::array<float, 8> neighbours{};
      std::size_t count = 0;
      // Same CFA colour sits 2 pixels away; skip neighbours outside the image
      // (clamping would land on a different colour).
      for (const auto& [dy, dx] : offsets) {
        const std::ptrdiff_t ny = static_cast<std::ptrdiff_t>(y) + dy;
        const std::ptrdiff_t nx = static_cast<std::ptrdiff_t>(x) + dx;
        if (ny < 0 || nx < 0 || ny >= static_cast<std::ptrdiff_t>(height) || nx >= static_cast<std::ptrdiff_t>(width)) {
          continue;
        }
        neighbours[count++] = source[static_cast<std::size_t>(ny), static_cast<std::size_t>(nx)];
      }
      target[y, x] = unless_hot(source[y, x], std::span<float>{neighbours}.first(count), params);
    }
  }
}

void HotPixelStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

}  // namespace rawdev::pipeline
