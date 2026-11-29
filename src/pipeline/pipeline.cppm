// Primary module interface of rawdev.pipeline.
//
// Stage 3: the base development pipeline, every algorithm written by hand.
//
//   RAW (uint16) --BlackLevelStage--> normalised float [0, 1]
//                --BilinearDemosaicStage--> camera RGB (skipped for ProRAW)
//                --FusedPointStage--> white balance, exposure, camera -> Rec.2020,
//                                     Rec.2020 -> sRGB and the sRGB curve in one pass
//                --OrientationStage--> rotated/mirrored as shot
//
// White balance comes after demosaicing so that the demosaiced image does
// not depend on any user setting and can be cached once per file (stage 4).
// For bilinear interpolation the result is the same except in clipped
// highlights. The separate WhiteBalanceStage, ColorMatrixStage and
// OutputEncodeStage do the same work as FusedPointStage in three passes;
// they remain as the unfused reference for tests and benchmarks.
//
// Each stage is its own type with its own Params and satisfies the
// PipelineStage concept: stage.process(input, output, params). Stages the
// engine can split into tiles also satisfy TileableStage.

module;

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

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

/// A stage that can process an image tile by tile: prepare() sizes the
/// output once, process_region() fills one region of it and may be called
/// for disjoint regions from several threads at once. `radius` is how far
/// outside its region a stage reads its input (the tile margin) for the given
/// parameters.
template <typename Stage>
concept TileableStage =
    PipelineStage<Stage> && requires(const Stage& stage, const typename Stage::Input& in, typename Stage::Output& out,
                                     const typename Stage::Params& params, const core::Region& region) {
      { stage.radius(params) } -> std::convertible_to<std::size_t>;
      { stage.prepare(in, out, params) } -> std::same_as<void>;
      { stage.output_region(in, params) } -> std::same_as<core::Region>;
      { stage.process_region(in, out, params, region) } -> std::same_as<void>;
    };

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

enum class PipelineErrorCode : std::uint8_t {
  /// White level not above the black level: nothing to normalise.
  InvalidLevels,
  /// White balance setting out of range (non-positive multiplier, temperature outside 2000-25000 K).
  InvalidWhiteBalance,
  /// Exposure outside -10 .. +10 EV.
  InvalidExposure,
  /// Contrast exponent outside 0.25 .. 4.
  InvalidContrast,
  OutOfMemory,
};

struct PipelineError {
  PipelineErrorCode code{};
  std::string message;
};

// ---------------------------------------------------------------------------
// Tone (stage 6)
// ---------------------------------------------------------------------------

/// Monotone cubic spline (Fritsch-Carlson) through control points in
/// [0, 1] x [0, 1], evaluated through a 1025-entry table. A monotone spline
/// never overshoots, so the curve cannot invert tones.
class ToneCurve {
 public:
  /// The identity curve.
  ToneCurve() = default;

  /// Points must have strictly increasing x; (0, 0) and (1, 1) are not
  /// added automatically.
  [[nodiscard]] static ToneCurve from_points(std::span<const std::array<float, 2>> points);

  /// Curve through (0,0), (0.25, 0.25 + 0.12 * shadows), (0.75, 0.75 + 0.12 *
  /// highlights), (1,1); shadows and highlights in -1 .. 1.
  [[nodiscard]] static ToneCurve shadows_highlights(float shadows, float highlights);

  /// Input clamped to [0, 1].
  [[nodiscard]] float operator()(float x) const noexcept;
  [[nodiscard]] bool is_identity() const noexcept { return lut_.empty(); }

 private:
  std::vector<float> lut_;  // empty = identity
};

/// Highlight reconstruction for one white-balanced camera pixel. A channel
/// whose sensor value was clipped only tells that the true value is at least
/// what was recorded; it is raised to the largest unclipped channel, so a
/// clipped green no longer leaves red and blue on top (pink sky) and the
/// pixel moves towards neutral.
[[nodiscard]] std::array<float, 3> recover_highlight(std::array<float, 3> rgb, std::array<bool, 3> clipped) noexcept;

/// Soft roll-off of linear values above 0.8 so values above 1 (recovered
/// highlights) still show detail instead of being clipped. Monotone, maps
/// [0.8, inf) onto [0.8, 1).
[[nodiscard]] float highlight_shoulder(float x) noexcept;

/// Moves a linear Rec.2020 colour towards (s < 1) or away from (s > 1) its
/// luminance; the luminance is unchanged.
[[nodiscard]] std::array<float, 3> saturate(std::array<float, 3> rgb, float s) noexcept;

/// Exposure change (EV) that brings the median luminance of a gamma-encoded
/// image to 18 % grey, from a 256-bin histogram; clamped to -5 .. +5.
[[nodiscard]] double auto_exposure_delta(const RgbImage& encoded);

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
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 0; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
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
/// Works for RGGB, BGGR, GRBG and GBRG and for the 6x6 Fujifilm X-Trans tile
/// (every 3x3 window of it holds all three colours; direct neighbours count
/// twice, diagonal ones once, as in dcraw; where the image border cuts the
/// window and a colour is missing, the 5x5 window is used for it).
/// Linear RGB input is passed through.
struct BilinearDemosaicStage {
  using Input = SensorFrame;
  using Output = RgbImage;
  using Params = BilinearDemosaicParams;
  /// 1 for Bayer, 2 for X-Trans at the image border.
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 2; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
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

struct FusedPointParams {
  /// R, G, B white balance multipliers; each channel is clipped at 1 after them.
  std::array<float, 3> white_balance{1.0F, 1.0F, 1.0F};
  /// Linear gain from the exposure setting (2^EV), applied after the clip.
  float exposure_gain = 1.0F;
  /// White-balanced camera RGB -> linear Rec.2020.
  core::Matrix3 camera_to_working = core::identity3();
  /// Contrast exponent around 18 % grey in the working space:
  /// x -> 0.18 * (x / 0.18)^contrast. 1 leaves the image unchanged.
  float contrast = 1.0F;
  /// Rebuild clipped channels from the unclipped ones and roll highlights off
  /// smoothly instead of clipping (see recover_highlight, highlight_shoulder).
  bool highlight_recovery = false;
  /// Saturation around the pixel's luminance (1 = unchanged, 0 = grey).
  float saturation = 1.0F;
  /// Tone curve applied to the gamma-encoded value (identity by default).
  ToneCurve curve;
};

/// Every per-pixel operation after demosaicing in a single pass: white
/// balance and clip, exposure, camera -> Rec.2020, Rec.2020 -> sRGB, clip and
/// the sRGB curve. The loops run over contiguous plane rows so the compiler
/// can vectorise them. Works in place.
struct FusedPointStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = FusedPointParams;
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 0; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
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
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 0; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  /// Regions of this stage are regions of the (possibly rotated) output.
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

struct StraightenParams {
  /// Rotation in degrees, positive = clockwise.
  double degrees = 0.0;
};

/// Size of a width x height image straightened by `degrees`: the largest
/// centred rectangle with the same aspect ratio that the rotated image covers
/// completely (no empty corners). At least 1 x 1.
[[nodiscard]] std::array<std::size_t, 2> straightened_size(std::size_t width, std::size_t height,
                                                           double degrees) noexcept;

/// Rotates the image by any angle around its centre (bilinear sampling) and
/// crops it to straightened_size, as a tilted horizon is fixed. Output must
/// be a different object than the input; a region of the output may read
/// from anywhere in the input.
struct StraightenStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = StraightenParams;
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 0; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

/// The part of the image to keep, as fractions of its width and height, so
/// the same crop fits the preview and the full-resolution export:
/// 0 <= left < right <= 1 and 0 <= top < bottom <= 1. The default keeps all.
struct CropRect {
  double left = 0.0;
  double top = 0.0;
  double right = 1.0;
  double bottom = 1.0;
  friend bool operator==(const CropRect&, const CropRect&) = default;
};

/// Pixels of a width x height image inside the crop, rounded to whole
/// pixels, at least 1 x 1 and inside the image. Values outside [0, 1] are
/// clamped and swapped edges are put in order.
[[nodiscard]] core::Region crop_region(const CropRect& crop, std::size_t width, std::size_t height) noexcept;

struct CropParams {
  CropRect crop{};
};

/// Keeps the crop_region of the image. Output must be a different object.
struct CropStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = CropParams;
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 0; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

/// The orientation that shows the image as `orientation` does and then turns
/// it by `quarter_turns` x 90 degrees clockwise (negative: anticlockwise), so
/// the user's rotation needs no stage of its own. Every EXIF orientation is a
/// horizontal mirror (or none) followed by 0-3 clockwise turns; the user's
/// turns add to those.
[[nodiscard]] io::Orientation rotate_orientation(io::Orientation orientation, int quarter_turns) noexcept;

static_assert(PipelineStage<BlackLevelStage>);
static_assert(PipelineStage<WhiteBalanceStage>);
static_assert(PipelineStage<BilinearDemosaicStage>);
static_assert(PipelineStage<ColorMatrixStage>);
static_assert(PipelineStage<OutputEncodeStage>);
static_assert(PipelineStage<OrientationStage>);
static_assert(PipelineStage<FusedPointStage>);
static_assert(TileableStage<BlackLevelStage>);
static_assert(TileableStage<BilinearDemosaicStage>);
static_assert(TileableStage<FusedPointStage>);
static_assert(TileableStage<OrientationStage>);
static_assert(TileableStage<StraightenStage>);
static_assert(TileableStage<CropStage>);

// ---------------------------------------------------------------------------
// Filters (stage 6), on the gamma-encoded output
// ---------------------------------------------------------------------------

struct GaussianBlurParams {
  float sigma = 1.0F;
};

/// Separable Gaussian blur (radius 3 sigma), borders clamped.
struct GaussianBlurStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = GaussianBlurParams;
  [[nodiscard]] static std::size_t radius(const Params& params) noexcept;
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

struct UnsharpMaskParams {
  /// Strength: out = in + amount * (in - blurred).
  float amount = 0.0F;
  float sigma = 1.0F;
};

/// Sharpening: adds back the difference between the image and its Gaussian blur.
struct UnsharpMaskStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = UnsharpMaskParams;
  [[nodiscard]] static std::size_t radius(const Params& params) noexcept;
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

struct BilateralParams {
  /// Spatial Gaussian sigma in pixels; the window radius is 2 sigma.
  float sigma_spatial = 1.5F;
  /// Range sigma on luminance differences (encoded values).
  float sigma_range = 0.05F;
};

/// Edge-preserving noise reduction: neighbours are weighted by distance and
/// by how close their luminance is, so edges (large differences) are kept.
struct BilateralStage {
  using Input = RgbImage;
  using Output = RgbImage;
  using Params = BilateralParams;
  [[nodiscard]] static std::size_t radius(const Params& params) noexcept;
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

struct HotPixelParams {
  /// A photosite is hot when it is more than twice as bright as the
  /// brightest same-colour neighbour and exceeds it by this much
  /// (normalised units).
  float threshold = 0.1F;
};

/// Removes hot pixels from the normalised mosaic: a photosite far brighter
/// than all 8 same-colour neighbours (2 pixels away) becomes their median.
/// Linear RGB input is passed through.
struct HotPixelStage {
  using Input = SensorFrame;
  using Output = SensorFrame;
  using Params = HotPixelParams;
  [[nodiscard]] static constexpr std::size_t radius(const Params& /*params*/) noexcept { return 2; }
  void process(const Input& in, Output& out, const Params& params) const;
  void prepare(const Input& in, Output& out, const Params& params) const;
  [[nodiscard]] core::Region output_region(const Input& in, const Params& params) const;
  void process_region(const Input& in, Output& out, const Params& params, const core::Region& region) const;
};

static_assert(TileableStage<GaussianBlurStage>);
static_assert(TileableStage<UnsharpMaskStage>);
static_assert(TileableStage<BilateralStage>);
static_assert(TileableStage<HotPixelStage>);

// ---------------------------------------------------------------------------
// Parameters resolved from metadata
// ---------------------------------------------------------------------------

/// White balance chosen by the camera (falls back to daylight if absent).
struct AsShotWhiteBalance {
  friend bool operator==(const AsShotWhiteBalance&, const AsShotWhiteBalance&) = default;
};
/// Daylight (D65) white balance from the camera colour matrix.
struct DaylightWhiteBalance {
  friend bool operator==(const DaylightWhiteBalance&, const DaylightWhiteBalance&) = default;
};
/// Explicit R, G, B multipliers.
struct ManualWhiteBalance {
  float red = 1.0F;
  float green = 1.0F;
  float blue = 1.0F;
  friend bool operator==(const ManualWhiteBalance&, const ManualWhiteBalance&) = default;
};
/// Colour temperature in kelvin (2000-25000) and tint (-100 green .. +100 magenta).
struct TemperatureWhiteBalance {
  double kelvin = 6504.0;
  double tint = 0.0;
  friend bool operator==(const TemperatureWhiteBalance&, const TemperatureWhiteBalance&) = default;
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
  /// Exposure correction in EV (-10 .. +10).
  double exposure_ev = 0.0;
  /// Contrast exponent (0.25 .. 4, 1 = unchanged), see FusedPointParams.
  double contrast = 1.0;
  /// Highlight recovery (off by default so the result matches dcraw).
  bool highlight_recovery = false;
  /// Tone curve sliders, -1 .. 1.
  double shadows = 0.0;
  double highlights = 0.0;
  /// Saturation 0 .. 2 (1 = unchanged).
  double saturation = 1.0;
  /// Noise reduction strength 0 .. 1 (0 = off), bilateral filter.
  double denoise = 0.0;
  /// Sharpening amount 0 .. 2 (0 = off) and radius (Gaussian sigma, pixels).
  double sharpen_amount = 0.0;
  double sharpen_radius = 1.0;
  /// Scale of the image relative to full resolution (preview < 1): filter
  /// radii shrink with it so the preview approximates the export.
  double filter_scale = 1.0;
  /// Replace hot pixels in the mosaic before demosaicing.
  bool remove_hot_pixels = true;

  // The user's geometry, after the camera orientation and in this order:
  /// Clockwise 90-degree turns (any integer, counted modulo 4).
  int quarter_turns = 0;
  /// Straightening in degrees, positive = clockwise, clamped to -45 .. 45.
  double straighten_degrees = 0.0;
  /// Crop of the turned and straightened image.
  CropRect crop{};

  friend bool operator==(const DevelopSettings&, const DevelopSettings&) = default;
};

/// The settings without the geometry are equal: the same pixels before the
/// geometry stages (a session then only has to redo those).
[[nodiscard]] bool same_look(const DevelopSettings& a, const DevelopSettings& b) noexcept;

inline constexpr double max_straighten_degrees = 45.0;

/// Geometry stages after the point stage and the filters; an empty optional
/// (or Normal orientation) skips the stage.
struct GeometryPlan {
  /// The camera orientation followed by the user's quarter turns.
  io::Orientation orientation = io::Orientation::Normal;
  std::optional<StraightenParams> straighten{};
  std::optional<CropParams> crop{};
  [[nodiscard]] bool empty() const noexcept { return orientation == io::Orientation::Normal && !straighten && !crop; }
};
[[nodiscard]] GeometryPlan geometry_plan(const io::RawMetadata& metadata, const DevelopSettings& settings) noexcept;

/// Filters to run after the point stage; empty optional = off.
struct FilterPlan {
  std::optional<BilateralParams> denoise;
  std::optional<UnsharpMaskParams> sharpen;
};
[[nodiscard]] FilterPlan filter_plan(const DevelopSettings& settings) noexcept;

/// Parameters of the fused point stage for a file and its settings.
[[nodiscard]] std::expected<FusedPointParams, PipelineError> point_params(const io::RawMetadata& metadata,
                                                                          const DevelopSettings& settings);

/// White level must be above the black level; returns the error otherwise.
[[nodiscard]] std::expected<BlackLevelParams, PipelineError> black_level_params(const io::RawMetadata& metadata);

/// Runs every stage. The result is gamma-encoded sRGB in [0, 1], upright,
/// then turned, straightened and cropped as the settings say.
[[nodiscard]] std::expected<RgbImage, PipelineError> develop(const io::RawImage& raw,
                                                             const DevelopSettings& settings = {});

}  // namespace rawdev::pipeline
