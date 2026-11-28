// Implementation unit of rawdev.ui.

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>

module rawdev.ui;

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace rawdev::ui {

pipeline::DevelopSettings to_settings(const SliderState& sliders) {
  pipeline::DevelopSettings settings;
  settings.exposure_ev = std::clamp(sliders.exposure_ev, exposure_min, exposure_max);
  if (sliders.camera_white_balance) {
    settings.white_balance = pipeline::AsShotWhiteBalance{};
  } else {
    settings.white_balance =
        pipeline::TemperatureWhiteBalance{.kelvin = std::clamp(sliders.temperature_k, temperature_min, temperature_max),
                                          .tint = std::clamp(sliders.tint, -tint_limit, tint_limit)};
  }
  const float contrast = std::clamp(sliders.contrast, -contrast_limit, contrast_limit);
  settings.contrast = std::exp2(static_cast<double>(contrast) / 100.0);
  settings.highlight_recovery = sliders.highlight_recovery;
  settings.shadows = std::clamp(sliders.shadows, -tone_limit, tone_limit) / 100.0;
  settings.highlights = std::clamp(sliders.highlights, -tone_limit, tone_limit) / 100.0;
  settings.saturation = 1.0 + (std::clamp(sliders.saturation, -tone_limit, tone_limit) / 100.0);
  settings.denoise = std::clamp(sliders.denoise, 0.0F, 100.0F) / 100.0;
  settings.sharpen_amount = std::clamp(sliders.sharpen, 0.0F, 100.0F) / 50.0;
  settings.sharpen_radius = std::clamp(sliders.sharpen_radius, sharpen_radius_min, sharpen_radius_max);
  return settings;
}

namespace {

/// Box average of `factor` x `factor` blocks of every plane.
[[nodiscard]] core::Image<std::uint16_t, 3> box_downscale(const core::Image<std::uint16_t, 3>& in, std::size_t factor) {
  if (factor <= 1) {
    return in;
  }
  const std::size_t width = in.width() / factor;
  const std::size_t height = in.height() / factor;
  core::Image<std::uint16_t, 3> out(width, height);
  for (std::size_t c = 0; c < 3; ++c) {
    const auto source = in.plane(c);
    auto target = out.plane(c);
    for (std::size_t y = 0; y < height; ++y) {
      for (std::size_t x = 0; x < width; ++x) {
        std::uint64_t sum = 0;
        for (std::size_t dy = 0; dy < factor; ++dy) {
          for (std::size_t dx = 0; dx < factor; ++dx) {
            sum += source[(y * factor) + dy, (x * factor) + dx];
          }
        }
        target[y, x] = static_cast<std::uint16_t>(sum / (factor * factor));
      }
    }
  }
  return out;
}

/// One RGB pixel per 2x2 CFA tile: R, mean of the two greens, B.
[[nodiscard]] core::Image<std::uint16_t, 3> bin_bayer(const io::BayerData& bayer) {
  const std::size_t width = bayer.mosaic.width() / 2;
  const std::size_t height = bayer.mosaic.height() / 2;
  core::Image<std::uint16_t, 3> out(width, height);
  const auto mosaic = bayer.mosaic.plane(0);
  for (std::size_t y = 0; y < height; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      std::array<std::uint32_t, 3> sum{};
      std::array<std::uint32_t, 3> count{};
      for (std::size_t dy = 0; dy < 2; ++dy) {
        for (std::size_t dx = 0; dx < 2; ++dx) {
          const auto color = bayer.cfa.at(dy, dx);
          const std::size_t c = color == io::CfaColor::Green2 ? 1 : static_cast<std::size_t>(color);
          sum[c] += mosaic[(2 * y) + dy, (2 * x) + dx];
          ++count[c];
        }
      }
      for (std::size_t c = 0; c < 3; ++c) {
        out.plane(c)[y, x] = static_cast<std::uint16_t>(count[c] > 0 ? sum[c] / count[c] : 0);
      }
    }
  }
  return out;
}

}  // namespace

io::RawImage make_preview(const io::RawImage& raw, std::size_t max_side) {
  core::Image<std::uint16_t, 3> rgb = std::holds_alternative<io::BayerData>(raw.data)
                                          ? bin_bayer(std::get<io::BayerData>(raw.data))
                                          : std::get<io::LinearRgbData>(raw.data).pixels;
  const std::size_t longest = std::max(rgb.width(), rgb.height());
  const std::size_t factor = max_side == 0 ? 1 : std::max<std::size_t>(1, (longest + max_side - 1) / max_side);
  io::RawImage preview{.metadata = raw.metadata, .data = io::LinearRgbData{.pixels = box_downscale(rgb, factor)}};
  // The binned pixels no longer sit on a CFA tile: a black pattern would be
  // indexed with the wrong period, so its mean is folded into the common level.
  auto& black = preview.metadata.black;
  if (!black.pattern.empty()) {
    std::uint64_t sum = 0;
    for (const unsigned v : black.pattern) {
      sum += v;
    }
    black.common += static_cast<unsigned>(sum / black.pattern.size());
    black.pattern.clear();
    black.pattern_rows = 0;
    black.pattern_cols = 0;
  }
  return preview;
}

Histogram histogram(const pipeline::RgbImage& image) {
  Histogram bins{};
  for (std::size_t c = 0; c < 3; ++c) {
    for (const float v : image.plane_data(c)) {
      const auto index = static_cast<std::size_t>(std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F);
      bins[c][index] += 1.0F;
    }
  }
  float highest = 0.0F;
  for (const auto& channel : bins) {
    highest = std::max(highest, *std::ranges::max_element(channel));
  }
  if (highest > 0.0F) {
    for (auto& channel : bins) {
      for (float& bin : channel) {
        bin /= highest;
      }
    }
  }
  return bins;
}

}  // namespace rawdev::ui
