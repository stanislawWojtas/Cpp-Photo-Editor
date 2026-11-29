// Primary module interface of rawdev.io.
//
// Loading RAW files through LibRaw into RawDev's own data structures (stage
// 2) and exporting developed images as JPEG, 16-bit PNG and 16-bit TIFF with
// an embedded sRGB ICC profile (stage 3). LibRaw, libjpeg, libpng and libtiff
// never leak into this interface. Every failure is reported through
// std::expected.

module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

export module rawdev.io;

import rawdev.core;

export namespace rawdev::io {

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/// Category of a loading failure.
enum class LoadErrorCode : std::uint8_t {
  /// The path does not exist.
  FileNotFound,
  /// The file exists but could not be read (permissions, directory, I/O error).
  ReadFailed,
  /// Not a RAW file, or a RAW file from a camera LibRaw does not know.
  UnsupportedFormat,
  /// Sensor layout RawDev does not process (X-Trans, Foveon, CMYG, Fuji SuperCCD).
  UnsupportedSensor,
  /// Known container, but the image data uses a codec that cannot be decoded
  /// (e.g. JPEG XL in recent Apple ProRAW files).
  UnsupportedCompression,
  /// The file is damaged or truncated.
  CorruptFile,
  /// Not enough memory to decode the image.
  OutOfMemory,
};

[[nodiscard]] constexpr std::string_view to_string(LoadErrorCode code) noexcept {
  switch (code) {
    case LoadErrorCode::FileNotFound:
      return "file not found";
    case LoadErrorCode::ReadFailed:
      return "cannot read file";
    case LoadErrorCode::UnsupportedFormat:
      return "unsupported file format or camera";
    case LoadErrorCode::UnsupportedSensor:
      return "unsupported sensor type";
    case LoadErrorCode::UnsupportedCompression:
      return "unsupported compression";
    case LoadErrorCode::CorruptFile:
      return "corrupt or truncated file";
    case LoadErrorCode::OutOfMemory:
      return "out of memory";
  }
  return "unknown error";
}

/// Loading failure: a category for code and a human-readable message for the user.
struct LoadError {
  LoadErrorCode code{};
  std::string message;
};

// ---------------------------------------------------------------------------
// Metadata
// ---------------------------------------------------------------------------

/// Colour of one photosite in a Bayer mosaic. The values match LibRaw's
/// channel indices, so they can index per-channel arrays such as
/// BlackLevels::per_channel or WhiteBalance::as_shot.
enum class CfaColor : std::uint8_t {
  Red = 0,
  Green = 1,
  Blue = 2,
  /// Second green of the 2x2 tile (same filter, kept apart for per-channel black levels).
  Green2 = 3,
};

/// Largest repeating tile of a colour filter array: 6 x 6 (Fujifilm X-Trans).
inline constexpr std::size_t max_cfa_period = 6;

/// The repeating colour filter tile, period x period, row-major, anchored at
/// the top-left pixel of the active area: 2 x 2 for Bayer, 6 x 6 for
/// Fujifilm X-Trans. `CfaPattern{{R, G, G2, B}}` is a 2 x 2 Bayer tile.
struct CfaPattern {
  std::array<CfaColor, max_cfa_period * max_cfa_period> colors{};
  std::size_t period = 2;

  [[nodiscard]] constexpr CfaColor at(std::size_t row, std::size_t col) const noexcept {
    return colors[((row % period) * period) + (col % period)];
  }

  [[nodiscard]] constexpr bool is_bayer() const noexcept { return period == 2; }

  /// "RGGB" and the like for Bayer (second green written as G), "X-Trans"
  /// for a 6 x 6 tile.
  [[nodiscard]] std::string name() const;

  friend constexpr bool operator==(const CfaPattern&, const CfaPattern&) = default;
};

/// Image orientation, using the EXIF Orientation tag values.
enum class Orientation : std::uint8_t {
  Normal = 1,
  MirrorHorizontal = 2,
  Rotate180 = 3,
  MirrorVertical = 4,
  Transpose = 5,
  Rotate90CW = 6,
  Transverse = 7,
  Rotate90CCW = 8,
};

/// Black (zero-signal) level. The black level of a photosite is
/// common + per_channel[colour] + pattern value at (row, col).
struct BlackLevels {
  unsigned common = 0;
  std::array<unsigned, 4> per_channel{};
  /// Optional repeating pattern (DNG BlackLevelRepeatDim); empty when absent.
  std::size_t pattern_rows = 0;
  std::size_t pattern_cols = 0;
  std::vector<unsigned> pattern;

  /// Total black level of the photosite at (row, col) of the active area.
  [[nodiscard]] unsigned at(std::size_t row, std::size_t col, CfaColor color) const noexcept;
};

/// White balance multipliers in R, G, B, G2 order.
struct WhiteBalance {
  /// As-shot multipliers chosen by the camera; std::nullopt when the file has none.
  std::optional<std::array<float, 4>> as_shot;
  /// Daylight multipliers derived from the colour matrix (LibRaw pre_mul); may be all zero.
  std::array<float, 4> daylight{};
};

struct ColorMatrices {
  /// XYZ (D65) -> camera native RGB, as stored in the file or in LibRaw's
  /// camera table (rows: camera R, G, B). All zeros when unknown.
  core::Matrix3 xyz_to_camera{};
  /// Inverse of xyz_to_camera: camera native RGB -> XYZ. std::nullopt when
  /// the matrix is unknown or singular.
  std::optional<core::Matrix3> camera_to_xyz;
};

struct CameraInfo {
  std::string make;
  std::string model;
  /// Make/model normalised by LibRaw (e.g. "Nikon" instead of "NIKON CORPORATION").
  std::string normalized_make;
  std::string normalized_model;
};

struct ShotInfo {
  float iso = 0.0F;
  float shutter_seconds = 0.0F;
  float aperture = 0.0F;
  float focal_length_mm = 0.0F;
  /// Capture time as a UNIX timestamp; 0 when unknown.
  std::int64_t timestamp = 0;
};

/// Sizes in pixels. The active (visible) area starts at (top_margin,
/// left_margin) inside the full sensor readout of raw_width x raw_height.
struct Dimensions {
  std::size_t width = 0;
  std::size_t height = 0;
  std::size_t raw_width = 0;
  std::size_t raw_height = 0;
  std::size_t top_margin = 0;
  std::size_t left_margin = 0;
};

struct RawMetadata {
  CameraInfo camera;
  ShotInfo shot;
  Dimensions size;
  Orientation orientation = Orientation::Normal;
  BlackLevels black;
  /// Saturation (white) level in raw units.
  unsigned white_level = 0;
  WhiteBalance white_balance;
  ColorMatrices color;
  /// DNG version as 0xAABBCCDD (e.g. 0x01040000 for 1.4), 0 for non-DNG files.
  std::uint32_t dng_version = 0;
};

// ---------------------------------------------------------------------------
// Sensor data
// ---------------------------------------------------------------------------

/// Classic colour-filter-array data: one value per photosite, still to be demosaiced.
struct BayerData {
  /// Active area of the sensor, width x height, raw units (black level not subtracted).
  core::Image<std::uint16_t, 1> mosaic;
  CfaPattern cfa;
};

/// Already demosaiced linear camera RGB (Apple ProRAW and other linear DNGs):
/// the pipeline skips demosaicing for this kind of data.
struct LinearRgbData {
  core::Image<std::uint16_t, 3> pixels;
};

using SensorData = std::variant<BayerData, LinearRgbData>;

struct RawImage {
  RawMetadata metadata;
  SensorData data;

  [[nodiscard]] bool is_bayer() const noexcept { return std::holds_alternative<BayerData>(data); }
  [[nodiscard]] bool is_linear_rgb() const noexcept { return std::holds_alternative<LinearRgbData>(data); }
};

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------

/// Loads a RAW file. Never throws for problems with the file itself; every
/// such problem is returned as a LoadError.
[[nodiscard]] std::expected<RawImage, LoadError> load_raw(const std::filesystem::path& path);

/// Same as load_raw, for a file already in memory (name is used in messages only).
[[nodiscard]] std::expected<RawImage, LoadError> load_raw_from_memory(std::span<const std::byte> bytes,
                                                                      std::string_view name = "<memory>");

/// Version of the LibRaw library RawDev was built against, e.g. "0.22.2-Release".
[[nodiscard]] std::string_view libraw_version() noexcept;

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

enum class ImageFormat : std::uint8_t {
  /// 8-bit baseline JPEG.
  Jpeg,
  /// 16-bit per channel PNG.
  Png16,
  /// 16-bit per channel TIFF, deflate compressed.
  Tiff16,
};

/// Format chosen by file extension (.jpg/.jpeg, .png, .tif/.tiff, any case).
[[nodiscard]] std::optional<ImageFormat> format_from_extension(const std::filesystem::path& path);

struct ExportOptions {
  ImageFormat format = ImageFormat::Jpeg;
  /// JPEG quality 1-100.
  int jpeg_quality = 92;
};

enum class ExportErrorCode : std::uint8_t {
  EmptyImage,
  InvalidOptions,
  EncodeFailed,
  WriteFailed,
};

struct ExportError {
  ExportErrorCode code{};
  std::string message;
};

/// Encodes gamma-encoded sRGB in [0, 1] (values are clamped) into the file
/// format, with the sRGB ICC profile embedded.
[[nodiscard]] std::expected<std::vector<std::byte>, ExportError> encode_image(const core::Image<float, 3>& srgb,
                                                                              const ExportOptions& options);

/// encode_image() and write the bytes to path (Unicode paths supported).
[[nodiscard]] std::expected<void, ExportError> export_image(const core::Image<float, 3>& srgb,
                                                            const std::filesystem::path& path,
                                                            const ExportOptions& options);

/// ICC v2 display profile for sRGB (IEC 61966-2-1), built by hand.
[[nodiscard]] std::vector<std::byte> srgb_icc_profile();

}  // namespace rawdev::io

export namespace rawdev::io::detail {

/// TIFF compression codes used by the TIFF/DNG scanner.
inline constexpr std::uint16_t tiff_compression_jpeg_xl = 52546;
inline constexpr std::uint16_t tiff_compression_lossy_jpeg = 34892;

/// Hand-written TIFF/DNG walker: returns the Compression tag of every IFD
/// (main chain and SubIFDs). Used to explain decoder failures, e.g. a DNG
/// compressed with JPEG XL. Returns an empty list for non-TIFF data; never
/// reads outside the buffer.
[[nodiscard]] std::vector<std::uint16_t> tiff_compressions(std::span<const std::byte> bytes);

}  // namespace rawdev::io::detail
