// Stage implementations of rawdev.pipeline (black level, white balance,
// bilinear demosaicing, colour matrix, fused point operations, output
// encoding, orientation).
//
// Tileable stages implement process_region(): it writes only the pixels of
// its region and reads at most `radius` pixels around it, so the engine can
// run disjoint regions on several threads. process() is prepare() plus one
// region covering the whole image, so tiled and untiled results are the same
// computation per pixel.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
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

void normalise_bayer(const io::BayerData& bayer, BayerFrame& frame, const BlackLevelParams& params,
                     const core::Region& region) {
  const float scale = level_scale(params);
  const auto in = bayer.mosaic.plane(0);
  auto out = frame.mosaic.plane(0);

  // Without a repeating pattern the black level only depends on the position
  // in the CFA tile (2 x 2 Bayer, 6 x 6 X-Trans), so it is looked up once
  // per tile position instead of per pixel.
  const std::size_t period = bayer.cfa.period;
  std::array<float, io::max_cfa_period * io::max_cfa_period> tile_black{};
  for (std::size_t i = 0; i < period * period; ++i) {
    const std::size_t row = i / period;
    const std::size_t col = i % period;
    tile_black[i] = static_cast<float>(params.black.at(row, col, bayer.cfa.at(row, col)));
  }
  const bool has_pattern = !params.black.pattern.empty();

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const float black = has_pattern ? static_cast<float>(params.black.at(y, x, bayer.cfa.at(y, x)))
                                      : tile_black[((y % period) * period) + (x % period)];
      out[y, x] = std::max(0.0F, (static_cast<float>(in[y, x]) - black) * scale);
    }
  }
}

void normalise_linear(const io::LinearRgbData& linear, RgbImage& image, const BlackLevelParams& params,
                      const core::Region& region) {
  const float scale = level_scale(params);
  for (std::size_t c = 0; c < 3; ++c) {
    const auto color = static_cast<io::CfaColor>(c);
    const auto in = linear.pixels.plane(c);
    auto out = image.plane(c);
    for (std::size_t y = region.y; y < region.bottom(); ++y) {
      for (std::size_t x = region.x; x < region.right(); ++x) {
        const auto black = static_cast<float>(params.black.at(y, x, color));
        out[y, x] = std::max(0.0F, (static_cast<float>(in[y, x]) - black) * scale);
      }
    }
  }
}

[[nodiscard]] constexpr bool swaps_axes(io::Orientation orientation) noexcept {
  return orientation == io::Orientation::Transpose || orientation == io::Orientation::Rotate90CW ||
         orientation == io::Orientation::Transverse || orientation == io::Orientation::Rotate90CCW;
}

/// Copies one region of the output from the source plane through map(x, y)
/// -> source coordinates. The switch is outside the loops; each case gets
/// its own inlined lambda.
template <typename Map>
void copy_oriented(RgbImage::ConstPlaneView source, RgbImage::PlaneView target, const core::Region& region, Map map) {
  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const auto [sx, sy] = map(x, y);
      target[y, x] = source[sy, sx];
    }
  }
}

struct Point {
  std::size_t x;
  std::size_t y;
};

void orient_region(io::Orientation orientation, RgbImage::ConstPlaneView source, RgbImage::PlaneView target,
                   const core::Region& region) {
  const std::size_t w = source.extent(1);  // source width
  const std::size_t h = source.extent(0);  // source height
  switch (orientation) {
    case io::Orientation::Normal:
      copy_oriented(source, target, region, [](std::size_t x, std::size_t y) { return Point{x, y}; });
      return;
    case io::Orientation::MirrorHorizontal:
      copy_oriented(source, target, region, [w](std::size_t x, std::size_t y) { return Point{w - 1 - x, y}; });
      return;
    case io::Orientation::Rotate180:
      copy_oriented(source, target, region,
                    [w, h](std::size_t x, std::size_t y) { return Point{w - 1 - x, h - 1 - y}; });
      return;
    case io::Orientation::MirrorVertical:
      copy_oriented(source, target, region, [h](std::size_t x, std::size_t y) { return Point{x, h - 1 - y}; });
      return;
    // The remaining four swap width and height: the output is h wide, w tall.
    case io::Orientation::Transpose:
      copy_oriented(source, target, region, [](std::size_t x, std::size_t y) { return Point{y, x}; });
      return;
    case io::Orientation::Rotate90CW:
      copy_oriented(source, target, region, [h](std::size_t x, std::size_t y) { return Point{y, h - 1 - x}; });
      return;
    case io::Orientation::Transverse:
      copy_oriented(source, target, region,
                    [w, h](std::size_t x, std::size_t y) { return Point{w - 1 - y, h - 1 - x}; });
      return;
    case io::Orientation::Rotate90CCW:
      copy_oriented(source, target, region, [w](std::size_t x, std::size_t y) { return Point{w - 1 - y, x}; });
      return;
  }
}

[[nodiscard]] std::array<std::array<float, 3>, 3> to_float(const core::Matrix3& m) noexcept {
  std::array<std::array<float, 3>, 3> result{};
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) {
      result[r][c] = static_cast<float>(m[r][c]);
    }
  }
  return result;
}

}  // namespace

// ---------------------------------------------------------------------------
// Black level
// ---------------------------------------------------------------------------

void BlackLevelStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  if (const auto* bayer = std::get_if<io::BayerData>(&in)) {
    out = BayerFrame{.mosaic = core::Image<float, 1>(bayer->mosaic.width(), bayer->mosaic.height()), .cfa = bayer->cfa};
  } else {
    const auto& linear = std::get<io::LinearRgbData>(in).pixels;
    out = RgbImage(linear.width(), linear.height());
  }
}

core::Region BlackLevelStage::output_region(const Input& in, const Params& /*params*/) const {
  if (const auto* bayer = std::get_if<io::BayerData>(&in)) {
    return core::full_region(bayer->mosaic.width(), bayer->mosaic.height());
  }
  const auto& linear = std::get<io::LinearRgbData>(in).pixels;
  return core::full_region(linear.width(), linear.height());
}

void BlackLevelStage::process_region(const Input& in, Output& out, const Params& params,
                                     const core::Region& region) const {
  if (const auto* bayer = std::get_if<io::BayerData>(&in)) {
    normalise_bayer(*bayer, std::get<BayerFrame>(out), params, region);
  } else {
    normalise_linear(std::get<io::LinearRgbData>(in), std::get<RgbImage>(out), params, region);
  }
}

void BlackLevelStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// White balance (unfused reference)
// ---------------------------------------------------------------------------

void WhiteBalanceStage::process(const Input& in, Output& out, const Params& params) const {
  if (&in != &out) {
    out = in;
  }
  const auto& m = params.multipliers;
  if (auto* bayer = std::get_if<BayerFrame>(&out)) {
    const std::size_t period = bayer->cfa.period;
    std::array<float, io::max_cfa_period * io::max_cfa_period> tile{};
    for (std::size_t i = 0; i < period * period; ++i) {
      tile[i] = m[channel_of(bayer->cfa.at(i / period, i % period))];
    }
    auto plane = bayer->mosaic.plane(0);
    for (std::size_t y = 0; y < bayer->mosaic.height(); ++y) {
      for (std::size_t x = 0; x < bayer->mosaic.width(); ++x) {
        plane[y, x] = std::min(1.0F, plane[y, x] * tile[((y % period) * period) + (x % period)]);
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

// ---------------------------------------------------------------------------
// Bilinear demosaicing
// ---------------------------------------------------------------------------

namespace {

/// Demosaicing of a tile other than 2 x 2 (Fujifilm X-Trans, 6 x 6): a
/// missing colour is the mean of the 3 x 3 neighbours that carry it, the
/// direct ones counted twice and the diagonal ones once, as dcraw's bilinear
/// interpolation does (on Bayer all same-colour neighbours of a site are of
/// one kind, so there it is the plain mean of the Bayer path). Every 3 x 3
/// window of the X-Trans tile holds red, green and blue, so only a window cut
/// by the image border can miss a colour; that colour then comes from the
/// 5 x 5 window, every photosite counted once.
void demosaic_tile(const BayerFrame& frame, RgbImage& out, const core::Region& region) {
  const std::size_t width = frame.mosaic.width();
  const std::size_t height = frame.mosaic.height();
  const std::size_t period = frame.cfa.period;
  const auto mosaic = frame.mosaic.plane(0);
  std::array<std::size_t, io::max_cfa_period * io::max_cfa_period> channel{};
  for (std::size_t i = 0; i < period * period; ++i) {
    channel[i] = channel_of(frame.cfa.at(i / period, i % period));
  }
  const auto channel_at = [&](std::size_t y, std::size_t x) { return channel[((y % period) * period) + (x % period)]; };
  std::array<RgbImage::PlaneView, 3> planes{out.plane(0), out.plane(1), out.plane(2)};

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    for (std::size_t x = region.x; x < region.right(); ++x) {
      std::array<float, 3> sum{};
      std::array<float, 3> weight{};
      // Weighted sums of every colour in the window of `reach` pixels around
      // (y, x), clipped at the image border.
      const auto gather = [&](std::size_t reach) {
        sum = {};
        weight = {};
        const std::size_t y0 = y > reach ? y - reach : 0;
        const std::size_t x0 = x > reach ? x - reach : 0;
        const std::size_t y1 = std::min(y + reach, height - 1);
        const std::size_t x1 = std::min(x + reach, width - 1);
        for (std::size_t ny = y0; ny <= y1; ++ny) {
          for (std::size_t nx = x0; nx <= x1; ++nx) {
            const std::size_t c = channel_at(ny, nx);
            const float w = reach == 1 && (ny == y || nx == x) ? 2.0F : 1.0F;
            sum[c] += w * mosaic[ny, nx];
            weight[c] += w;
          }
        }
      };
      gather(1);
      if (weight[0] == 0.0F || weight[1] == 0.0F || weight[2] == 0.0F) {
        gather(2);  // border: a colour is missing from the cut 3 x 3 window
      }
      const std::size_t own = channel_at(y, x);
      for (std::size_t c = 0; c < 3; ++c) {
        float value = 0.0F;
        if (c == own) {
          value = mosaic[y, x];
        } else if (weight[c] > 0.0F) {
          value = sum[c] / weight[c];
        }
        planes[c][y, x] = value;
      }
    }
  }
}

}  // namespace

void BilinearDemosaicStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  if (const auto* rgb = std::get_if<RgbImage>(&in)) {
    out = RgbImage(rgb->width(), rgb->height());
  } else {
    const auto& mosaic = std::get<BayerFrame>(in).mosaic;
    out = RgbImage(mosaic.width(), mosaic.height());
  }
}

core::Region BilinearDemosaicStage::output_region(const Input& in, const Params& /*params*/) const {
  if (const auto* rgb = std::get_if<RgbImage>(&in)) {
    return core::full_region(rgb->width(), rgb->height());
  }
  const auto& mosaic = std::get<BayerFrame>(in).mosaic;
  return core::full_region(mosaic.width(), mosaic.height());
}

void BilinearDemosaicStage::process_region(const Input& in, Output& out, const Params& /*params*/,
                                           const core::Region& region) const {
  if (const auto* rgb = std::get_if<RgbImage>(&in)) {
    // ProRAW and other linear DNGs are already demosaiced: copy the region.
    for (std::size_t c = 0; c < 3; ++c) {
      const auto source = rgb->plane(c);
      auto target = out.plane(c);
      for (std::size_t y = region.y; y < region.bottom(); ++y) {
        for (std::size_t x = region.x; x < region.right(); ++x) {
          target[y, x] = source[y, x];
        }
      }
    }
    return;
  }

  const auto& bayer = std::get<BayerFrame>(in);
  if (!bayer.cfa.is_bayer()) {
    demosaic_tile(bayer, out, region);
    return;
  }
  const std::size_t width = bayer.mosaic.width();
  const std::size_t height = bayer.mosaic.height();
  const auto mosaic = bayer.mosaic.plane(0);
  const std::array<std::size_t, 4> tile{channel_of(bayer.cfa.at(0, 0)), channel_of(bayer.cfa.at(0, 1)),
                                        channel_of(bayer.cfa.at(1, 0)), channel_of(bayer.cfa.at(1, 1))};
  std::array<RgbImage::PlaneView, 3> planes{out.plane(0), out.plane(1), out.plane(2)};

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    // Neighbours are clipped at the image border, never at the tile border:
    // the stage reads up to `radius` = 1 pixel outside its region.
    const std::size_t y0 = y > 0 ? y - 1 : 0;
    const std::size_t y1 = std::min(y + 1, height - 1);
    for (std::size_t x = region.x; x < region.right(); ++x) {
      const std::size_t x0 = x > 0 ? x - 1 : 0;
      const std::size_t x1 = std::min(x + 1, width - 1);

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

void BilinearDemosaicStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Colour matrix and output encoding (unfused reference)
// ---------------------------------------------------------------------------

void ColorMatrixStage::process(const Input& in, Output& out, const Params& params) const {
  if (&in != &out) {
    out = in;
  }
  const auto m = to_float(params.matrix);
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

// ---------------------------------------------------------------------------
// Fused point operations
// ---------------------------------------------------------------------------

void FusedPointStage::prepare(const Input& in, Output& out, const Params& /*params*/) const {
  if (&in != &out) {
    out = RgbImage(in.width(), in.height());
  }
}

core::Region FusedPointStage::output_region(const Input& in, const Params& /*params*/) const {
  return core::full_region(in.width(), in.height());
}

void FusedPointStage::process_region(const Input& in, Output& out, const Params& params,
                                     const core::Region& region) const {
  const auto& wb = params.white_balance;
  const float gain = params.exposure_gain;
  const auto m = to_float(params.camera_to_working);
  const auto o = to_float(rec2020_to_srgb);
  const float contrast = params.contrast;
  const bool apply_contrast = contrast != 1.0F;
  constexpr float grey = 0.18F;
  // Power curve pivoting on 18 % grey; negative values (out of gamut) stay linear.
  const auto curve = [contrast](float x) { return x > 0.0F ? grey * std::pow(x / grey, contrast) : x; };
  const bool recovery = params.highlight_recovery;
  constexpr float sensor_clip = 0.999F;  // normalised value of a saturated photosite
  const float saturation = params.saturation;
  const bool apply_saturation = saturation != 1.0F;
  const bool apply_tone_curve = !params.curve.is_identity();

  for (std::size_t y = region.y; y < region.bottom(); ++y) {
    // Contiguous row segments of the three input and output planes.
    const std::size_t offset = (y * in.width()) + region.x;
    const auto r_in = in.plane_data(0).subspan(offset, region.width);
    const auto g_in = in.plane_data(1).subspan(offset, region.width);
    const auto b_in = in.plane_data(2).subspan(offset, region.width);
    const auto r_out = out.plane_data(0).subspan(offset, region.width);
    const auto g_out = out.plane_data(1).subspan(offset, region.width);
    const auto b_out = out.plane_data(2).subspan(offset, region.width);

    for (std::size_t i = 0; i < region.width; ++i) {
      float r = 0.0F;
      float g = 0.0F;
      float b = 0.0F;
      if (recovery) {
        // Keep values above 1, rebuild clipped channels from unclipped ones.
        const auto rebuilt =
            recover_highlight({r_in[i] * wb[0], g_in[i] * wb[1], b_in[i] * wb[2]},
                              {r_in[i] >= sensor_clip, g_in[i] >= sensor_clip, b_in[i] >= sensor_clip});
        r = rebuilt[0] * gain;
        g = rebuilt[1] * gain;
        b = rebuilt[2] * gain;
      } else {
        // White balance, clipped like the sensor, then exposure.
        r = std::min(r_in[i] * wb[0], 1.0F) * gain;
        g = std::min(g_in[i] * wb[1], 1.0F) * gain;
        b = std::min(b_in[i] * wb[2], 1.0F) * gain;
      }
      // Camera -> Rec.2020 (working space).
      float wr = (m[0][0] * r) + (m[0][1] * g) + (m[0][2] * b);
      float wg = (m[1][0] * r) + (m[1][1] * g) + (m[1][2] * b);
      float wbl = (m[2][0] * r) + (m[2][1] * g) + (m[2][2] * b);
      if (apply_contrast) {
        wr = curve(wr);
        wg = curve(wg);
        wbl = curve(wbl);
      }
      if (apply_saturation) {
        const auto s = saturate({wr, wg, wbl}, saturation);
        wr = s[0];
        wg = s[1];
        wbl = s[2];
      }
      // Rec.2020 -> sRGB.
      float sr = (o[0][0] * wr) + (o[0][1] * wg) + (o[0][2] * wbl);
      float sg = (o[1][0] * wr) + (o[1][1] * wg) + (o[1][2] * wbl);
      float sb = (o[2][0] * wr) + (o[2][1] * wg) + (o[2][2] * wbl);
      if (recovery) {
        // Roll highlights off instead of clipping them.
        sr = highlight_shoulder(sr);
        sg = highlight_shoulder(sg);
        sb = highlight_shoulder(sb);
      }
      // Clip, encode, tone curve.
      r_out[i] = srgb_encode(sr);
      g_out[i] = srgb_encode(sg);
      b_out[i] = srgb_encode(sb);
      if (apply_tone_curve) {
        r_out[i] = params.curve(r_out[i]);
        g_out[i] = params.curve(g_out[i]);
        b_out[i] = params.curve(b_out[i]);
      }
    }
  }
}

void FusedPointStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

// ---------------------------------------------------------------------------
// Orientation
// ---------------------------------------------------------------------------

void OrientationStage::prepare(const Input& in, Output& out, const Params& params) const {
  const bool swap = swaps_axes(params.orientation);
  out = RgbImage(swap ? in.height() : in.width(), swap ? in.width() : in.height());
}

core::Region OrientationStage::output_region(const Input& in, const Params& params) const {
  const bool swap = swaps_axes(params.orientation);
  return core::full_region(swap ? in.height() : in.width(), swap ? in.width() : in.height());
}

void OrientationStage::process_region(const Input& in, Output& out, const Params& params,
                                      const core::Region& region) const {
  for (std::size_t c = 0; c < 3; ++c) {
    orient_region(params.orientation, in.plane(c), out.plane(c), region);
  }
}

void OrientationStage::process(const Input& in, Output& out, const Params& params) const {
  prepare(in, out, params);
  process_region(in, out, params, output_region(in, params));
}

namespace {

/// An orientation as "mirror horizontally (or not), then turn clockwise".
struct TurnedMirror {
  int turns;    // 0..3 clockwise quarter turns
  bool mirror;  // horizontal mirror before the turns
};

// Index: EXIF value - 1. Transpose is the mirror then three clockwise turns,
// Transverse the mirror then one (see the maps in orient_region).
constexpr std::array<TurnedMirror, 8> as_turns{{{.turns = 0, .mirror = false},
                                                {.turns = 0, .mirror = true},
                                                {.turns = 2, .mirror = false},
                                                {.turns = 2, .mirror = true},
                                                {.turns = 3, .mirror = true},
                                                {.turns = 1, .mirror = false},
                                                {.turns = 1, .mirror = true},
                                                {.turns = 3, .mirror = false}}};

}  // namespace

io::Orientation rotate_orientation(io::Orientation orientation, int quarter_turns) noexcept {
  const TurnedMirror start = as_turns[static_cast<std::size_t>(orientation) - 1];
  const int turns = (((start.turns + quarter_turns) % 4) + 4) % 4;
  for (std::size_t i = 0; i < as_turns.size(); ++i) {
    if (as_turns[i].turns == turns && as_turns[i].mirror == start.mirror) {
      return static_cast<io::Orientation>(i + 1);
    }
  }
  return orientation;  // unreachable: every (turns, mirror) pair is in the table
}

}  // namespace rawdev::pipeline
