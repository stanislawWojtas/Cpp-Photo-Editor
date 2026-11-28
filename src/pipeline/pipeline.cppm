// Primary module interface of rawdev.pipeline.
//
// Stage 3: the base development pipeline, every algorithm written by hand.
//
//   RAW (uint16) --BlackLevelStage--> normalised float [0, 1]
//                --WhiteBalanceStage--> white balanced, clipped at 1
//                --BilinearDemosaicStage--> camera RGB (skipped for ProRAW)
//                --ColorMatrixStage--> linear Rec.2020 (working space)
//                --OutputEncodeStage--> sRGB, gamma encoded through a constexpr LUT
//                --OrientationStage--> rotated/mirrored as shot
//
// Each stage is its own type with its own Params and satisfies the
// PipelineStage concept: stage.process(input, output, params).

module;

#include <array>
#include <concepts>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <variant>

export module rawdev.pipeline;

export import :color;
export import :gamma;

import rawdev.core;
import rawdev.io;

export namespace rawdev::pipeline {

// ---------------------------------------------------------------------------
// Data flowing between stages
// ---------------------------------------------------------------------------

/// Normalised Bayer mosaic: one float per photosite, 0 = black, 1 = white level.
struct BayerFrame {
  core::Image<float, 1> mosaic;
  io::CfaPattern cfa;
};

/// Three planes of float. The meaning (camera RGB, Rec.2020, encoded sRGB)
/// depends on the stage that produced it.
using RgbImage = core::Image<float, 3>;

/// Sensor data after black level subtraction: mosaic or linear RGB (ProRAW).
using SensorFrame = std::variant<BayerFrame, RgbImage>;

/// A pipeline stage: a type with Input, Output and Params types and a const
/// process(input, output, params) member. Stages that work in place accept
/// the same object as input and output.
template <typename Stage>
concept PipelineStage =
    requires {
      typename Stage::Input;
      typename Stage::Output;
      typename Stage::Params;
    } && requires(const Stage& stage, const typename Stage::Input& in, typename Stage::Output& out,
                  const typename Stage::Params& params) {
      { stage.process(in, out, params) } -> std::same_as<void>;
    };

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

enum class PipelineErrorCode : std::uint8_t {
  /// White level not above the black level: nothing to normalise.
  InvalidLevels,
  /// White balance setting out of range (non-positive multiplier, temperature outside 2000-25000 K).
  InvalidWhiteBalance,
  OutOfMemory,
};

struct PipelineError {
  PipelineErrorCode code{};
  std::string message;
};

// ---------------------------------------------------------------------------
// Stages
// ---------------------------------------------------------------------------

struct BlackLevelParams {
  io::BlackLevels black;
  unsigned white_level = 0;
};

/// Subtracts the black level (common, per channel and repeating pattern) and
/// scales so that the white level maps to 1. Values below black clamp to 0.
struct BlackLevelStage {
  using Input = io::SensorData;
  using Output = SensorFrame;
  using Params = BlackLevelParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

struct WhiteBalanceParams {
  /// R, G, B multipliers (the second green uses G).
  std::array<float, 3> multipliers{1.0F, 1.0F, 1.0F};
};

/// Multiplies each colour by its multiplier and clips at 1, so that clipped
/// highlights stay neutral instead of turning magenta.
struct WhiteBalanceStage {
  using Input = SensorFrame;
  using Output = SensorFrame;
  using Params = WhiteBalanceParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

struct BilinearDemosaicParams {};

/// Bilinear demosaicing: every missing colour of a photosite is the mean of
/// the 3x3 neighbours that carry that colour; the measured colour is kept.
/// Works for RGGB, BGGR, GRBG and GBRG; linear RGB input is passed through.
struct BilinearDemosaicStage {
  using Input = SensorFrame;
  using Output = RgbImage;
  using Params = BilinearDemosaicParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

struct ColorMatrixParams {
  core::Matrix3 matrix = core::identity3();
};

/// Applies a 3x3 matrix to every pixel (camera RGB -> linear Rec.2020).
struct ColorMatrixStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = ColorMatrixParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

struct OutputEncodeParams {};

/// Linear Rec.2020 -> linear sRGB (constexpr matrix), clip to [0, 1], sRGB
/// transfer function through the constexpr lookup table.
struct OutputEncodeStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = OutputEncodeParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

struct OrientationParams {
  io::Orientation orientation = io::Orientation::Normal;
};

/// Rotates/mirrors the image so it displays upright. Output must be a
/// different object than the input.
struct OrientationStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = OrientationParams;
  void process(const Input& in, Output& out, const Params& params) const;
};

static_assert(PipelineStage<BlackLevelStage>);
static_assert(PipelineStage<WhiteBalanceStage>);
static_assert(PipelineStage<BilinearDemosaicStage>);
static_assert(PipelineStage<ColorMatrixStage>);
static_assert(PipelineStage<OutputEncodeStage>);
static_assert(PipelineStage<OrientationStage>);

// ---------------------------------------------------------------------------
// Parameters resolved from metadata
// ---------------------------------------------------------------------------

/// White balance chosen by the camera (falls back to daylight if absent).
struct AsShotWhiteBalance {};
/// Daylight (D65) white balance from the camera colour matrix.
struct DaylightWhiteBalance {};
/// Explicit R, G, B multipliers.
struct ManualWhiteBalance {
  float red = 1.0F;
  float green = 1.0F;
  float blue = 1.0F;
};
/// Colour temperature in kelvin (2000-25000) and tint (-100 green .. +100 magenta).
struct TemperatureWhiteBalance {
  double kelvin = 6504.0;
  double tint = 0.0;
};

using WhiteBalanceSetting =
    std::variant<AsShotWhiteBalance, DaylightWhiteBalance, ManualWhiteBalance, TemperatureWhiteBalance>;

/// CIE 1931 chromaticity of a light of the given colour temperature: CIE
/// daylight locus above 4000 K, Planckian locus (Kim et al. approximation)
/// below.
[[nodiscard]] std::array<double, 2> chromaticity_from_temperature(double kelvin) noexcept;

/// Multipliers normalised so that the smallest one is 1 (as dcraw does).
[[nodiscard]] std::expected<std::array<float, 3>, PipelineError> resolve_white_balance(
    const WhiteBalanceSetting& setting, const io::RawMetadata& metadata);

/// White-balanced camera RGB -> linear Rec.2020. The camera matrix rows are
/// normalised so that camera white (1, 1, 1) maps to Rec.2020 white. Without
/// a camera matrix the camera is assumed to be sRGB.
[[nodiscard]] core::Matrix3 camera_to_rec2020(const io::RawMetadata& metadata) noexcept;

// ---------------------------------------------------------------------------
// Whole pipeline
// ---------------------------------------------------------------------------

struct DevelopSettings {
  WhiteBalanceSetting white_balance = AsShotWhiteBalance{};
};

/// Runs every stage. The result is gamma-encoded sRGB in [0, 1], upright.
[[nodiscard]] std::expected<RgbImage, PipelineError> develop(const io::RawImage& raw,
                                                             const DevelopSettings& settings = {});

}  // namespace rawdev::pipeline
