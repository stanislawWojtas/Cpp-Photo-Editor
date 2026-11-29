// RAW loading through LibRaw (implementation unit of rawdev.io).
//
// The file is read into memory by RawDev and handed to LibRaw with
// open_buffer(). This keeps path handling (Unicode paths on Windows,
// "file not found" vs "cannot read") on our side, and LibRaw only ever sees
// bytes. LibRaw is used to decode the sensor data and to read metadata; all
// processing happens later in RawDev's own pipeline.

module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <libraw/libraw.h>

module rawdev.io;

import rawdev.core;

namespace rawdev::io {

namespace {

constexpr unsigned filters_xtrans = 9;

/// Bytes a decoder may request past the end of the file before the file is
/// considered truncated. Several LibRaw decoders read in fixed pages (the
/// Panasonic reader loads 0x4000-byte blocks) or prefetch bits, and on a valid
/// file whose sensor data is the last thing in it they ask for a little more
/// than what is left.
constexpr std::int64_t overread_tolerance = 64 * 1024;

/// Bytes the declared sensor data may reach past the end of the file. Some
/// formats round the declared size up (the Fujifilm X-S10's compressed RAF
/// declares 16 bytes more than the file holds, and its decoder reads nothing
/// past the end); a truncated file misses far more than this.
constexpr std::int64_t declared_size_slack = 1024;

/// LibRaw's in-memory stream that counts how many bytes decoders asked for
/// beyond the end of the data. Many decoders ignore short reads and would
/// silently fill the rest of a truncated image with garbage.
class CheckedBufferStream final : public LibRaw_buffer_datastream {
 public:
  explicit CheckedBufferStream(std::span<const std::byte> bytes)
      : LibRaw_buffer_datastream(bytes.data(), bytes.size()) {}

  int read(void* ptr, size_t size, size_t nmemb) override {
    const INT64 available = std::max<INT64>(0, this->size() - tell());
    const auto requested = static_cast<INT64>(size * nmemb);
    if (requested > available) {
      overread_ += requested - available;
    }
    return LibRaw_buffer_datastream::read(ptr, size, nmemb);
  }

  int get_char() override {
    const int c = LibRaw_buffer_datastream::get_char();
    if (c < 0) {
      ++overread_;
    }
    return c;
  }

  /// Total bytes requested past the end since the last reset.
  [[nodiscard]] std::int64_t overread() const noexcept { return overread_; }
  void reset_overread() noexcept { overread_ = 0; }

 private:
  std::int64_t overread_ = 0;
};

/// LibRaw with access to where the sensor data lives in the file (LibRaw
/// keeps it in protected members).
class RawDecoder final : public LibRaw {
 public:
  /// End offset of the raw sensor data, when the format declares its size.
  [[nodiscard]] std::optional<std::int64_t> raw_data_end() const noexcept {
    const auto& unpacker = libraw_internal_data.unpacker_data;
    if (unpacker.data_offset <= 0 || unpacker.data_size <= 0) {
      return std::nullopt;
    }
    return unpacker.data_offset + unpacker.data_size;
  }
};

/// Decides whether a successfully unpacked file was actually cut short.
[[nodiscard]] bool looks_truncated(const RawDecoder& raw, const CheckedBufferStream& stream, std::size_t file_size) {
  // Either the declared sensor data does not fit in the file, or decoders ran
  // well past the end (formats that do not declare the data size). A small
  // overread is normal prefetching and not an error.
  if (const auto end = raw.raw_data_end(); end && *end > static_cast<std::int64_t>(file_size) + declared_size_slack) {
    return true;
  }
  return stream.overread() > overread_tolerance;
}

[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

[[nodiscard]] std::unexpected<LoadError> fail(LoadErrorCode code, std::string_view name, std::string_view detail) {
  std::string message{name};
  message += ": ";
  message += to_string(code);
  if (!detail.empty()) {
    message += " (";
    message += detail;
    message += ')';
  }
  return std::unexpected(LoadError{.code = code, .message = std::move(message)});
}

/// Copies a fixed-size, possibly not NUL-terminated C string from LibRaw.
template <std::size_t N>
[[nodiscard]] std::string from_c_array(const char (&text)[N]) {
  const auto* end = std::find(std::begin(text), std::end(text), '\0');
  return {std::begin(text), end};
}

[[nodiscard]] bool uses_codec_we_cannot_decode(std::span<const std::byte> bytes) {
  const auto compressions = detail::tiff_compressions(bytes);
  return std::ranges::any_of(compressions, [](std::uint16_t c) {
    return c == detail::tiff_compression_jpeg_xl || c == detail::tiff_compression_lossy_jpeg;
  });
}

[[nodiscard]] std::string_view codec_name(std::span<const std::byte> bytes) {
  const auto compressions = detail::tiff_compressions(bytes);
  if (std::ranges::find(compressions, detail::tiff_compression_jpeg_xl) != compressions.end()) {
    return "JPEG XL compressed DNG";
  }
  return "lossy JPEG compressed DNG";
}

/// Maps a LibRaw error code from open_buffer() or unpack() to a LoadError.
[[nodiscard]] std::unexpected<LoadError> libraw_failure(int rc, std::span<const std::byte> bytes,
                                                        std::string_view name) {
  const std::string_view detail = libraw_strerror(rc);
  switch (rc) {
    case LIBRAW_FILE_UNSUPPORTED:
    case LIBRAW_NOT_IMPLEMENTED:
      if (uses_codec_we_cannot_decode(bytes)) {
        return fail(LoadErrorCode::UnsupportedCompression, name, codec_name(bytes));
      }
      return fail(LoadErrorCode::UnsupportedFormat, name, detail);
    case LIBRAW_UNSUFFICIENT_MEMORY:
    case LIBRAW_MEMPOOL_OVERFLOW:
      return fail(LoadErrorCode::OutOfMemory, name, detail);
    default:
      // LIBRAW_IO_ERROR (unexpected end of data), LIBRAW_DATA_ERROR,
      // LIBRAW_TOO_BIG (dimensions out of range), LIBRAW_BAD_CROP, ...
      return fail(LoadErrorCode::CorruptFile, name, detail);
  }
}

[[nodiscard]] Orientation orientation_from_flip(int flip) {
  // LibRaw "flip" bits: 1 = mirror horizontally, 2 = mirror vertically, 4 = transpose.
  constexpr std::array<Orientation, 8> table{
      Orientation::Normal,    Orientation::MirrorHorizontal, Orientation::MirrorVertical, Orientation::Rotate180,
      Orientation::Transpose, Orientation::Rotate90CCW,      Orientation::Rotate90CW,     Orientation::Transverse};
  if (flip < 0 || flip >= static_cast<int>(table.size())) {
    return Orientation::Normal;
  }
  return table[static_cast<std::size_t>(flip)];
}

template <std::size_t Rows>
[[nodiscard]] core::Matrix3 to_matrix3(const float (&m)[Rows][3]) {
  core::Matrix3 result{};
  for (std::size_t row = 0; row < 3; ++row) {
    for (std::size_t col = 0; col < 3; ++col) {
      result[row][col] = static_cast<double>(m[row][col]);
    }
  }
  return result;
}

[[nodiscard]] bool is_zero(const core::Matrix3& m) {
  return std::ranges::all_of(
      m, [](const auto& row) { return std::ranges::all_of(row, [](double v) { return v == 0.0; }); });
}

/// XYZ -> camera matrix. LibRaw fills cam_xyz from its camera table or from
/// the file; for many DNGs it stays empty and the matrix is only available
/// as the DNG ColorMatrix tags, preferably the one for D65.
[[nodiscard]] core::Matrix3 xyz_to_camera_matrix(const libraw_colordata_t& color) {
  if (auto matrix = to_matrix3(color.cam_xyz); !is_zero(matrix)) {
    return matrix;
  }
  constexpr unsigned short illuminant_d65 = 21;
  std::optional<core::Matrix3> fallback;
  for (const auto& dng : color.dng_color) {
    const auto matrix = to_matrix3(dng.colormatrix);
    if (is_zero(matrix)) {
      continue;
    }
    if (dng.illuminant == illuminant_d65) {
      return matrix;
    }
    fallback = matrix;  // the last one is usually the daylight-like illuminant
  }
  return fallback.value_or(core::Matrix3{});
}

[[nodiscard]] RawMetadata read_metadata(const LibRaw& raw) {
  const auto& idata = raw.imgdata.idata;
  const auto& sizes = raw.imgdata.sizes;
  const auto& color = raw.imgdata.color;
  const auto& other = raw.imgdata.other;

  RawMetadata meta;
  meta.camera = CameraInfo{.make = from_c_array(idata.make),
                           .model = from_c_array(idata.model),
                           .normalized_make = from_c_array(idata.normalized_make),
                           .normalized_model = from_c_array(idata.normalized_model)};
  meta.shot = ShotInfo{.iso = other.iso_speed,
                       .shutter_seconds = other.shutter,
                       .aperture = other.aperture,
                       .focal_length_mm = other.focal_len,
                       .timestamp = static_cast<std::int64_t>(other.timestamp)};
  meta.size = Dimensions{.width = sizes.width,
                         .height = sizes.height,
                         .raw_width = sizes.raw_width,
                         .raw_height = sizes.raw_height,
                         .top_margin = sizes.top_margin,
                         .left_margin = sizes.left_margin};
  meta.orientation = orientation_from_flip(sizes.flip);
  meta.dng_version = idata.dng_version;

  // Black levels: common value, per-channel offsets in cblack[0..3], and an
  // optional repeating pattern of cblack[4] rows x cblack[5] columns stored
  // from cblack[6] on.
  meta.black.common = color.black;
  for (std::size_t c = 0; c < 4; ++c) {
    meta.black.per_channel[c] = color.cblack[c];
  }
  const std::size_t pattern_rows = color.cblack[4];
  const std::size_t pattern_cols = color.cblack[5];
  const std::size_t cblack_capacity = std::size(color.cblack) - 6;
  if (pattern_rows > 0 && pattern_cols > 0 && pattern_rows * pattern_cols <= cblack_capacity) {
    meta.black.pattern_rows = pattern_rows;
    meta.black.pattern_cols = pattern_cols;
    meta.black.pattern.assign(std::begin(color.cblack) + 6,
                              std::begin(color.cblack) + 6 + static_cast<std::ptrdiff_t>(pattern_rows * pattern_cols));
  }
  meta.white_level = color.maximum;

  if (color.cam_mul[0] > 0.0F && color.cam_mul[1] > 0.0F && color.cam_mul[2] > 0.0F) {
    std::array<float, 4> as_shot{color.cam_mul[0], color.cam_mul[1], color.cam_mul[2], color.cam_mul[3]};
    if (as_shot[3] <= 0.0F) {
      as_shot[3] = as_shot[1];  // LibRaw leaves G2 at 0 when it equals G
    }
    meta.white_balance.as_shot = as_shot;
  }
  for (std::size_t c = 0; c < 4; ++c) {
    meta.white_balance.daylight[c] = color.pre_mul[c];
  }

  meta.color.xyz_to_camera = xyz_to_camera_matrix(color);
  meta.color.camera_to_xyz = core::invert(meta.color.xyz_to_camera);
  return meta;
}

/// Rejects sensor layouts the pipeline does not handle; called after open_buffer().
[[nodiscard]] std::optional<std::unexpected<LoadError>> check_supported(LibRaw& raw, std::string_view name) {
  const auto& idata = raw.imgdata.idata;
  if (idata.is_foveon != 0) {
    return fail(LoadErrorCode::UnsupportedSensor, name, "Sigma Foveon sensors are not supported");
  }
  if (raw.is_fuji_rotated() != 0) {
    return fail(LoadErrorCode::UnsupportedSensor, name, "Fujifilm SuperCCD sensors are not supported");
  }
  if (idata.colors != 3) {
    return fail(LoadErrorCode::UnsupportedSensor, name, "only RGB sensors are supported (found CMYG or monochrome)");
  }
  if (raw.is_sraw() != 0 || raw.is_nikon_sraw() != 0) {
    return fail(LoadErrorCode::UnsupportedFormat, name, "reduced-size sRAW/mRAW files are not supported");
  }
  if (raw.is_floating_point() != 0) {
    return fail(LoadErrorCode::UnsupportedFormat, name, "floating-point DNG files are not supported");
  }
  return std::nullopt;
}

/// Copies an interleaved pixel buffer of LibRaw (raw_image, color3_image or
/// color4_image) into planar storage, cropped to the active area.
template <std::size_t Channels, std::size_t Stride>
[[nodiscard]] std::expected<core::Image<std::uint16_t, Channels>, LoadError> copy_active_area(
    const std::uint16_t* source, const libraw_image_sizes_t& sizes, std::string_view name) {
  const std::size_t width = sizes.width;
  const std::size_t height = sizes.height;
  const std::size_t top = sizes.top_margin;
  const std::size_t left = sizes.left_margin;
  const std::size_t pitch = sizes.raw_pitch / (sizeof(std::uint16_t) * Stride);  // pixels per row

  if (width == 0 || height == 0 || top + height > sizes.raw_height || left + width > sizes.raw_width ||
      pitch < sizes.raw_width) {
    return fail(LoadErrorCode::CorruptFile, name, "image dimensions are inconsistent");
  }

  auto image = core::Image<std::uint16_t, Channels>::create(width, height);
  if (!image) {
    return fail(LoadErrorCode::OutOfMemory, name, core::to_string(image.error()));
  }
  for (std::size_t c = 0; c < Channels; ++c) {
    auto plane = image->plane(c);
    for (std::size_t y = 0; y < height; ++y) {
      const std::uint16_t* row = source + ((top + y) * pitch * Stride);
      for (std::size_t x = 0; x < width; ++x) {
        plane[y, x] = row[((left + x) * Stride) + c];
      }
    }
  }
  return std::move(*image);
}

[[nodiscard]] std::expected<SensorData, LoadError> read_sensor_data(LibRaw& raw, std::string_view name) {
  const auto& sizes = raw.imgdata.sizes;
  const auto& rawdata = raw.imgdata.rawdata;

  if (raw.imgdata.idata.filters != 0 && rawdata.raw_image != nullptr) {
    auto mosaic = copy_active_area<1, 1>(rawdata.raw_image, sizes, name);
    if (!mosaic) {
      return std::unexpected(std::move(mosaic.error()));
    }
    // LibRaw reports the colour of every photosite of the active area; the
    // tile repeats every 2 pixels for Bayer and every 6 for X-Trans.
    CfaPattern cfa{.period = raw.imgdata.idata.filters == filters_xtrans ? max_cfa_period : 2};
    for (std::size_t row = 0; row < cfa.period; ++row) {
      for (std::size_t col = 0; col < cfa.period; ++col) {
        const int index = raw.COLOR(static_cast<int>(row), static_cast<int>(col));
        if (index < 0 || index > 3) {
          return fail(LoadErrorCode::UnsupportedSensor, name, "unknown colour filter layout");
        }
        cfa.colors[(row * cfa.period) + col] = static_cast<CfaColor>(index);
      }
    }
    return BayerData{.mosaic = std::move(*mosaic), .cfa = cfa};
  }

  if (raw.imgdata.idata.filters == 0) {
    std::expected<core::Image<std::uint16_t, 3>, LoadError> pixels =
        fail(LoadErrorCode::UnsupportedFormat, name, "no decodable image data");
    if (rawdata.color4_image != nullptr) {
      pixels = copy_active_area<3, 4>(&rawdata.color4_image[0][0], sizes, name);
    } else if (rawdata.color3_image != nullptr) {
      pixels = copy_active_area<3, 3>(&rawdata.color3_image[0][0], sizes, name);
    }
    if (!pixels) {
      return std::unexpected(std::move(pixels.error()));
    }
    return LinearRgbData{.pixels = std::move(*pixels)};
  }

  return fail(LoadErrorCode::UnsupportedFormat, name, "no decodable image data");
}

}  // namespace

std::string CfaPattern::name() const {
  if (!is_bayer()) {
    return "X-Trans";
  }
  std::string text;
  for (const CfaColor c : std::span{colors}.first(4)) {
    switch (c) {
      case CfaColor::Red:
        text += 'R';
        break;
      case CfaColor::Green:
      case CfaColor::Green2:
        text += 'G';
        break;
      case CfaColor::Blue:
        text += 'B';
        break;
    }
  }
  return text;
}

unsigned BlackLevels::at(std::size_t row, std::size_t col, CfaColor color) const noexcept {
  unsigned value = common + per_channel[static_cast<std::size_t>(color)];
  if (pattern_rows > 0 && pattern_cols > 0 && pattern.size() == pattern_rows * pattern_cols) {
    value += pattern[((row % pattern_rows) * pattern_cols) + (col % pattern_cols)];
  }
  return value;
}

std::expected<RawImage, LoadError> load_raw_from_memory(std::span<const std::byte> bytes, std::string_view name) {
  if (bytes.empty()) {
    return fail(LoadErrorCode::CorruptFile, name, "file is empty");
  }
  try {
    // The stream must outlive the LibRaw object, which only borrows it.
    CheckedBufferStream stream{bytes};
    // LibRaw keeps large internal tables, so it lives on the heap.
    auto raw = std::make_unique<RawDecoder>();

    if (const int rc = raw->open_datastream(&stream); rc != LIBRAW_SUCCESS) {
      return libraw_failure(rc, bytes, name);
    }
    if (auto unsupported = check_supported(*raw, name)) {
      return *std::move(unsupported);
    }
    stream.reset_overread();
    if (const int rc = raw->unpack(); rc != LIBRAW_SUCCESS) {
      return libraw_failure(rc, bytes, name);
    }
    if (looks_truncated(*raw, stream, bytes.size())) {
      return fail(LoadErrorCode::CorruptFile, name,
                  "image data ends before the end of the sensor data (truncated file)");
    }

    auto data = read_sensor_data(*raw, name);
    if (!data) {
      return std::unexpected(std::move(data.error()));
    }
    return RawImage{.metadata = read_metadata(*raw), .data = std::move(*data)};
  } catch (const std::bad_alloc&) {
    return fail(LoadErrorCode::OutOfMemory, name, "");
  } catch (const std::exception& error) {
    return fail(LoadErrorCode::CorruptFile, name, error.what());
  }
}

std::expected<RawImage, LoadError> load_raw(const std::filesystem::path& path) {
  const std::string name = path_to_utf8(path);

  std::error_code ec;
  const auto status = std::filesystem::status(path, ec);
  if (status.type() == std::filesystem::file_type::not_found) {
    return fail(LoadErrorCode::FileNotFound, name, "");
  }
  if (ec) {
    return fail(LoadErrorCode::ReadFailed, name, ec.message());
  }
  if (!std::filesystem::is_regular_file(status)) {
    return fail(LoadErrorCode::ReadFailed, name, "not a regular file");
  }

  std::vector<std::byte> bytes;
  try {
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
      return fail(LoadErrorCode::ReadFailed, name, "cannot open file");
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
      return fail(LoadErrorCode::ReadFailed, name, "cannot determine file size");
    }
    bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
      return fail(LoadErrorCode::ReadFailed, name, "I/O error while reading");
    }
  } catch (const std::bad_alloc&) {
    return fail(LoadErrorCode::OutOfMemory, name, "file does not fit in memory");
  }
  return load_raw_from_memory(bytes, name);
}

std::string_view libraw_version() noexcept {
  return LibRaw::version();
}

}  // namespace rawdev::io
