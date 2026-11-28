// Parameter resolution (white balance, colour matrix) and the whole pipeline
// (implementation unit of rawdev.pipeline).

module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

module rawdev.pipeline;

import rawdev.core;
import rawdev.io;

namespace rawdev::pipeline {

namespace {

using Multipliers = std::array<float, 3>;
using WbResult = std::expected<Multipliers, PipelineError>;

[[nodiscard]] std::unexpected<PipelineError> fail(PipelineErrorCode code, std::string message) {
  return std::unexpected<PipelineError>(PipelineError{.code = code, .message = std::move(message)});
}

/// Divides by the smallest multiplier; nullopt-like failure if any is not positive.
[[nodiscard]] WbResult normalised(std::array<double, 3> m) {
  if (!(m[0] > 0.0 && m[1] > 0.0 && m[2] > 0.0) || !std::isfinite(m[0] + m[1] + m[2])) {
    return fail(PipelineErrorCode::InvalidWhiteBalance, "white balance multipliers must be positive");
  }
  const double lowest = std::min({m[0], m[1], m[2]});
  return WbResult{std::in_place, Multipliers{static_cast<float>(m[0] / lowest), static_cast<float>(m[1] / lowest),
                                             static_cast<float>(m[2] / lowest)}};
}

[[nodiscard]] bool has_matrix(const io::RawMetadata& metadata) noexcept {
  return std::ranges::any_of(metadata.color.xyz_to_camera, [](const auto& row) {
    return std::ranges::any_of(row, [](double v) { return v != 0.0; });
  });
}

/// Multipliers that make a light of the given XYZ neutral in camera space.
[[nodiscard]] WbResult multipliers_for_white(const io::RawMetadata& metadata, const std::array<double, 3>& xyz) {
  const auto camera = apply(metadata.color.xyz_to_camera, xyz);
  return normalised({1.0 / camera[0], 1.0 / camera[1], 1.0 / camera[2]});
}

[[nodiscard]] WbResult daylight(const io::RawMetadata& metadata) {
  const auto& d = metadata.white_balance.daylight;
  if (d[0] > 0.0F && d[1] > 0.0F && d[2] > 0.0F) {
    return normalised({d[0], d[1], d[2]});
  }
  if (has_matrix(metadata)) {
    return multipliers_for_white(metadata, d65_white);
  }
  return normalised({1.0, 1.0, 1.0});
}

}  // namespace

std::array<double, 2> chromaticity_from_temperature(double kelvin) noexcept {
  const double t = kelvin;
  const double t2 = t * t;
  const double t3 = t2 * t;
  if (t >= 4000.0) {
    // CIE daylight locus.
    const double x = t <= 7000.0 ? (-4.6070e9 / t3) + (2.9678e6 / t2) + (0.09911e3 / t) + 0.244063
                                 : (-2.0064e9 / t3) + (1.9018e6 / t2) + (0.24748e3 / t) + 0.237040;
    return {x, (-3.0 * x * x) + (2.870 * x) - 0.275};
  }
  // Planckian locus, Kim et al. (2002) cubic spline approximation.
  const double x = (-0.2661239e9 / t3) - (0.2343589e6 / t2) + (0.8776956e3 / t) + 0.179910;
  const double x2 = x * x;
  const double x3 = x2 * x;
  const double y = t <= 2222.0 ? (-1.1063814 * x3) - (1.34811020 * x2) + (2.18555832 * x) - 0.20219683
                               : (-0.9549476 * x3) - (1.37418593 * x2) + (2.09137015 * x) - 0.16748867;
  return {x, y};
}

std::expected<std::array<float, 3>, PipelineError> resolve_white_balance(const WhiteBalanceSetting& setting,
                                                                         const io::RawMetadata& metadata) {
  return std::visit(
      [&metadata](const auto& wb) -> WbResult {
        using T = std::decay_t<decltype(wb)>;
        if constexpr (std::is_same_v<T, AsShotWhiteBalance>) {
          if (const auto& shot = metadata.white_balance.as_shot) {
            return normalised({(*shot)[0], (*shot)[1], (*shot)[2]});
          }
          return daylight(metadata);
        } else if constexpr (std::is_same_v<T, DaylightWhiteBalance>) {
          return daylight(metadata);
        } else if constexpr (std::is_same_v<T, ManualWhiteBalance>) {
          return normalised({wb.red, wb.green, wb.blue});
        } else {
          if (!(wb.kelvin >= 2000.0 && wb.kelvin <= 25000.0) || !(wb.tint >= -100.0 && wb.tint <= 100.0)) {
            return fail(PipelineErrorCode::InvalidWhiteBalance, "temperature must be 2000-25000 K and tint -100..100");
          }
          if (!has_matrix(metadata)) {
            return fail(PipelineErrorCode::InvalidWhiteBalance,
                        "temperature white balance needs the camera colour matrix");
          }
          const auto [x, y] = chromaticity_from_temperature(wb.kelvin);
          auto result = multipliers_for_white(metadata, {x / y, 1.0, (1.0 - x - y) / y});
          if (!result) {
            return result;
          }
          // Tint: positive values add magenta by lowering green (factor 0.5 .. 2).
          auto m = *result;
          m[1] *= static_cast<float>(std::exp2(-wb.tint / 100.0));
          return normalised({m[0], m[1], m[2]});
        }
      },
      setting);
}

core::Matrix3 camera_to_rec2020(const io::RawMetadata& metadata) noexcept {
  if (!has_matrix(metadata)) {
    return srgb_to_rec2020;
  }
  // camera <- Rec.2020, rows normalised so Rec.2020 white gives camera (1,1,1)
  // (white balance has already made the camera's white neutral).
  core::Matrix3 camera_from_working = core::multiply(metadata.color.xyz_to_camera, rec2020_to_xyz);
  for (auto& row : camera_from_working) {
    const double sum = row[0] + row[1] + row[2];
    if (sum != 0.0) {
      for (double& v : row) {
        v /= sum;
      }
    }
  }
  return core::invert(camera_from_working).value_or(srgb_to_rec2020);
}

std::expected<BlackLevelParams, PipelineError> black_level_params(const io::RawMetadata& metadata) {
  const unsigned lowest = metadata.black.common + *std::ranges::min_element(metadata.black.per_channel);
  if (metadata.white_level <= lowest) {
    return fail(PipelineErrorCode::InvalidLevels, "white level " + std::to_string(metadata.white_level) +
                                                      " is not above the black level " + std::to_string(lowest));
  }
  return std::expected<BlackLevelParams, PipelineError>{
      std::in_place, BlackLevelParams{.black = metadata.black, .white_level = metadata.white_level}};
}

std::expected<FusedPointParams, PipelineError> point_params(const io::RawMetadata& metadata,
                                                            const DevelopSettings& settings) {
  if (!(settings.exposure_ev >= -10.0 && settings.exposure_ev <= 10.0)) {
    return fail(PipelineErrorCode::InvalidExposure, "exposure must be between -10 and +10 EV");
  }
  if (!(settings.saturation >= 0.0 && settings.saturation <= 2.0)) {
    return fail(PipelineErrorCode::InvalidContrast, "saturation must be between 0 and 2");
  }
  if (!(settings.contrast >= 0.25 && settings.contrast <= 4.0)) {
    return fail(PipelineErrorCode::InvalidContrast, "contrast must be between 0.25 and 4");
  }
  const auto multipliers = resolve_white_balance(settings.white_balance, metadata);
  if (!multipliers) {
    return std::unexpected<PipelineError>(multipliers.error());
  }
  return std::expected<FusedPointParams, PipelineError>{
      std::in_place, FusedPointParams{.white_balance = *multipliers,
                                      .exposure_gain = static_cast<float>(std::exp2(settings.exposure_ev)),
                                      .camera_to_working = camera_to_rec2020(metadata),
                                      .contrast = static_cast<float>(settings.contrast),
                                      .highlight_recovery = settings.highlight_recovery,
                                      .saturation = static_cast<float>(settings.saturation),
                                      .curve = ToneCurve::shadows_highlights(static_cast<float>(settings.shadows),
                                                                             static_cast<float>(settings.highlights))}};
}

FilterPlan filter_plan(const DevelopSettings& settings) noexcept {
  FilterPlan plan;
  const double scale = std::clamp(settings.filter_scale, 0.05, 1.0);
  if (settings.denoise > 0.0) {
    const double strength = std::min(settings.denoise, 1.0);
    plan.denoise = BilateralParams{.sigma_spatial = static_cast<float>(std::max((1.0 + (2.0 * strength)) * scale, 0.5)),
                                   .sigma_range = static_cast<float>(0.02 + (0.08 * strength))};
  }
  if (settings.sharpen_amount > 0.0) {
    plan.sharpen = UnsharpMaskParams{.amount = static_cast<float>(std::min(settings.sharpen_amount, 2.0)),
                                     .sigma = static_cast<float>(std::max(settings.sharpen_radius * scale, 0.5))};
  }
  return plan;
}

std::expected<RgbImage, PipelineError> develop(const io::RawImage& raw, const DevelopSettings& settings) {
  const auto& meta = raw.metadata;
  const auto levels = black_level_params(meta);
  if (!levels) {
    return std::unexpected<PipelineError>(levels.error());
  }
  const auto points = point_params(meta, settings);
  if (!points) {
    return std::unexpected<PipelineError>(points.error());
  }

  try {
    SensorFrame frame;
    BlackLevelStage{}.process(raw.data, frame, *levels);
    if (settings.remove_hot_pixels) {
      SensorFrame cleaned;
      HotPixelStage{}.process(frame, cleaned, {});
      frame = std::move(cleaned);
    }

    RgbImage rgb;
    BilinearDemosaicStage{}.process(frame, rgb, {});
    frame = SensorFrame{};  // release the mosaic early

    FusedPointStage{}.process(rgb, rgb, *points);
    const FilterPlan filters = filter_plan(settings);
    if (filters.denoise) {
      RgbImage denoised;
      BilateralStage{}.process(rgb, denoised, *filters.denoise);
      rgb = std::move(denoised);
    }
    if (filters.sharpen) {
      RgbImage sharpened;
      UnsharpMaskStage{}.process(rgb, sharpened, *filters.sharpen);
      rgb = std::move(sharpened);
    }

    // Orientation (camera + user turns), straightening, crop.
    const GeometryPlan geometry = geometry_plan(meta, settings);
    const auto step = [&rgb](const auto& stage, const auto& params) {
      RgbImage next;
      stage.process(rgb, next, params);
      rgb = std::move(next);
    };
    if (geometry.orientation != io::Orientation::Normal) {
      step(OrientationStage{}, OrientationParams{.orientation = geometry.orientation});
    }
    if (geometry.straighten) {
      step(StraightenStage{}, *geometry.straighten);
    }
    if (geometry.crop) {
      step(CropStage{}, *geometry.crop);
    }
    return std::expected<RgbImage, PipelineError>{std::in_place, std::move(rgb)};
  } catch (const std::bad_alloc&) {
    return fail(PipelineErrorCode::OutOfMemory, "not enough memory to develop the image");
  }
}

}  // namespace rawdev::pipeline
