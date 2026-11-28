// Stage implementations of rawdev.pipeline (black level, white balance,
// bilinear demosaicing, colour matrix, output encoding, orientation).

module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>

module rawdev.pipeline;

import rawdev.core;
import rawdev.io;

namespace rawdev::pipeline {

namespace {

/// R, G, B plane index of a CFA colour (the second green is green).
[[nodiscard]] constexpr std::size_t channel_of(io::CfaColor color) noexcept {
  return color == io::CfaColor::Green2 ? 1 : static_cast<std::size_t>(color);
}

/// Lowest black level of any photosite: subtracted values are scaled by
/// 1 / (white - lowest black), as dcraw does.
[[nodiscard]] unsigned lowest_black(const io::BlackLevels& black) noexcept {
  unsigned lowest = *std::ranges::min_element(black.per_channel);
  if (!black.pattern.empty()) {
    lowest += *std::ranges::min_element(black.pattern);
  }
  return black.common + lowest;
}

[[nodiscard]] float level_scale(const BlackLevelParams& params) noexcept {
  const unsigned black = lowest_black(params.black);
  const unsigned range = params.white_level > black ? params.white_level - black : 1U;
  return 1.0F / static_cast<float>(range);
}

[[nodiscard]] BayerFrame normalise_bayer(const io::BayerData& bayer, const BlackLevelParams& params) {
  const auto& source = bayer.mosaic;
  BayerFrame frame{.mosaic = core::Image<float, 1>(source.width(), source.height()), .cfa = bayer.cfa};
  const float scale = level_scale(params);
  const auto in = source.plane(0);
  auto out = frame.mosaic.plane(0);

  // Without a repeating pattern the black level only depends on the 2x2 CFA
  // position, so it is looked up once instead of per pixel.
  std::array<float, 4> tile_black{};
  for (std::size_t i = 0; i < 4; ++i) {
    tile_black[i] = static_cast<float>(params.black.at(i / 2, i % 2, bayer.cfa.at(i / 2, i % 2)));
  }
  const bool has_pattern = !params.black.pattern.empty();

  for (std::size_t y = 0; y < source.height(); ++y) {
    for (std::size_t x = 0; x < source.width(); ++x) {
      const float black = has_pattern ? static_cast<float>(params.black.at(y, x, bayer.cfa.at(y, x)))
                                      : tile_black[((y % 2) * 2) + (x % 2)];
      out[y, x] = std::max(0.0F, (static_cast<float>(in[y, x]) - black) * scale);
    }
  }
  return frame;
}

[[nodiscard]] RgbImage normalise_linear(const io::LinearRgbData& linear, const BlackLevelParams& params) {
  const auto& source = linear.pixels;
  RgbImage image(source.width(), source.height());
  const float scale = level_scale(params);
  for (std::size_t c = 0; c < 3; ++c) {
    const auto color = static_cast<io::CfaColor>(c);
    const auto in = source.plane(c);
    auto out = image.plane(c);
    for (std::size_t y = 0; y < source.height(); ++y) {
      for (std::size_t x = 0; x < source.width(); ++x) {
        const auto black = static_cast<float>(params.black.at(y, x, color));
        out[y, x] = std::max(0.0F, (static_cast<float>(in[y, x]) - black) * scale);
      }
    }
  }
  return image;
}

/// Calls f(out_x, out_y, src_x, src_y) for every output pixel of an
/// orientation transform of a width x height source.
template <typename F>
void for_each_oriented(io::Orientation orientation, std::size_t width, std::size_t height, F&& f) {
  const std::size_t w = width;
  const std::size_t h = height;
  switch (orientation) {
    case io::Orientation::Normal:
      for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
          f(x, y, x, y);
        }
      }
      return;
    case io::Orientation::MirrorHorizontal:
      for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
          f(x, y, w - 1 - x, y);
        }
      }
      return;
    case io::Orientation::Rotate180:
      for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
          f(x, y, w - 1 - x, h - 1 - y);
        }
      }
      return;
    case io::Orientation::MirrorVertical:
      for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
          f(x, y, x, h - 1 - y);
        }
      }
      return;
    // The remaining four swap width and height: output is h wide, w tall.
    case io::Orientation::Transpose:
      for (std::size_t y = 0; y < w; ++y) {
        for (std::size_t x = 0; x < h; ++x) {
          f(x, y, y, x);
        }
      }
      return;
    case io::Orientation::Rotate90CW:
      for (std::size_t y = 0; y < w; ++y) {
        for (std::size_t x = 0; x < h; ++x) {
          f(x, y, y, h - 1 - x);
        }
      }
      return;
    case io::Orientation::Transverse:
      for (std::size_t y = 0; y < w; ++y) {
        for (std::size_t x = 0; x < h; ++x) {
          f(x, y, w - 1 - y, h - 1 - x);
        }
      }
      return;
    case io::Orientation::Rotate90CCW:
      for (std::size_t y = 0; y < w; ++y) {
        for (std::size_t x = 0; x < h; ++x) {
          f(x, y, w - 1 - y, x);
        }
      }
      return;
  }
}

[[nodiscard]] constexpr bool swaps_axes(io::Orientation orientation) noexcept {
  return orientation == io::Orientation::Transpose || orientation == io::Orientation::Rotate90CW ||
         orientation == io::Orientation::Transverse || orientation == io::Orientation::Rotate90CCW;
}

}  // namespace

// ---------------------------------------------------------------------------

void BlackLevelStage::process(const Input& in, Output& out, const Params& params) const {
  if (const auto* bayer = std::get_if<io::BayerData>(&in)) {
    out = normalise_bayer(*bayer, params);
  } else {
    out = normalise_linear(std::get<io::LinearRgbData>(in), params);
  }
}

void WhiteBalanceStage::process(const Input& in, Output& out, const Params& params) const {
  if (&in != &out) {
    out = in;
  }
  const auto& m = params.multipliers;
  if (auto* bayer = std::get_if<BayerFrame>(&out)) {
    const std::array<float, 4> tile{m[channel_of(bayer->cfa.at(0, 0))], m[channel_of(bayer->cfa.at(0, 1))],
                                    m[channel_of(bayer->cfa.at(1, 0))], m[channel_of(bayer->cfa.at(1, 1))]};
    auto plane = bayer->mosaic.plane(0);
    for (std::size_t y = 0; y < bayer->mosaic.height(); ++y) {
      for (std::size_t x = 0; x < bayer->mosaic.width(); ++x) {
        plane[y, x] = std::min(1.0F, plane[y, x] * tile[((y % 2) * 2) + (x % 2)]);
      }
    }
    return;
  }
  auto& rgb = std::get<RgbImage>(out);
  for (std::size_t c = 0; c < 3; ++c) {
    for (float& value : rgb.plane_data(c)) {
      value = std::min(1.0F, value * m[c]);
    }
  }
}

void BilinearDemosaicStage::process(const Input& in, Output& out, const Params& /*params*/) const {
  if (const auto* rgb = std::get_if<RgbImage>(&in)) {
    out = *rgb;  // ProRAW and other linear DNGs are already demosaiced
    return;
  }
  const auto& bayer = std::get<BayerFrame>(in);
  const std::size_t width = bayer.mosaic.width();
  const std::size_t height = bayer.mosaic.height();
  const auto mosaic = bayer.mosaic.plane(0);
  const std::array<std::size_t, 4> tile{channel_of(bayer.cfa.at(0, 0)), channel_of(bayer.cfa.at(0, 1)),
                                        channel_of(bayer.cfa.at(1, 0)), channel_of(bayer.cfa.at(1, 1))};

  out = RgbImage(width, height);
  std::array<RgbImage::PlaneView, 3> planes{out.plane(0), out.plane(1), out.plane(2)};

  for (std::size_t y = 0; y < height; ++y) {
    const std::size_t y0 = y > 0 ? y - 1 : 0;
    const std::size_t y1 = std::min(y + 1, height - 1);
    for (std::size_t x = 0; x < width; ++x) {
      const std::size_t x0 = x > 0 ? x - 1 : 0;
      const std::size_t x1 = std::min(x + 1, width - 1);

      // Sum every colour over the 3x3 neighbourhood (clipped at the border).
      std::array<float, 3> sum{};
      std::array<int, 3> count{};
      for (std::size_t ny = y0; ny <= y1; ++ny) {
        for (std::size_t nx = x0; nx <= x1; ++nx) {
          const std::size_t c = tile[((ny % 2) * 2) + (nx % 2)];
          sum[c] += mosaic[ny, nx];
          ++count[c];
        }
      }

      const std::size_t own = tile[((y % 2) * 2) + (x % 2)];
      for (std::size_t c = 0; c < 3; ++c) {
        float value = 0.0F;
        if (c == own) {
          value = mosaic[y, x];
        } else if (count[c] > 0) {
          value = sum[c] / static_cast<float>(count[c]);
        }
        planes[c][y, x] = value;
      }
    }
  }
}

void ColorMatrixStage::process(const Input& in, Output& out, const Params& params) const {
  if (&in != &out) {
    out = in;
  }
  std::array<std::array<float, 3>, 3> m{};
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) {
      m[r][c] = static_cast<float>(params.matrix[r][c]);
    }
  }
  auto p0 = out.plane_data(0);
  auto p1 = out.plane_data(1);
  auto p2 = out.plane_data(2);
  for (std::size_t i = 0; i < p0.size(); ++i) {
    const float a = p0[i];
    const float b = p1[i];
    const float c = p2[i];
    p0[i] = (m[0][0] * a) + (m[0][1] * b) + (m[0][2] * c);
    p1[i] = (m[1][0] * a) + (m[1][1] * b) + (m[1][2] * c);
    p2[i] = (m[2][0] * a) + (m[2][1] * b) + (m[2][2] * c);
  }
}

void OutputEncodeStage::process(const Input& in, Output& out, const Params& /*params*/) const {
  ColorMatrixStage{}.process(in, out, ColorMatrixParams{.matrix = rec2020_to_srgb});
  for (std::size_t c = 0; c < 3; ++c) {
    for (float& value : out.plane_data(c)) {
      value = srgb_encode(value);  // clamps to [0, 1]
    }
  }
}

void OrientationStage::process(const Input& in, Output& out, const Params& params) const {
  const bool swap = swaps_axes(params.orientation);
  out = RgbImage(swap ? in.height() : in.width(), swap ? in.width() : in.height());
  for (std::size_t c = 0; c < 3; ++c) {
    const auto source = in.plane(c);
    auto target = out.plane(c);
    for_each_oriented(
        params.orientation, in.width(), in.height(),
        [&](std::size_t x, std::size_t y, std::size_t sx, std::size_t sy) { target[y, x] = source[sy, sx]; });
  }
}

}  // namespace rawdev::pipeline
