// Image export: JPEG (libjpeg-turbo), 16-bit PNG (libpng) and 16-bit TIFF
// (libtiff), each with the sRGB ICC profile (implementation unit of rawdev.io).
//
// Every encoder writes into memory; the file is written once at the end with
// std::ofstream, so Unicode paths work the same way on every system.
//
// libjpeg and libpng report fatal errors with longjmp. The functions that
// call setjmp keep only trivially destructible locals between setjmp and the
// library calls; buffers that own memory are created before setjmp and
// outlive it.

module;

#if defined(_MSC_VER)
#pragma warning(disable : 4611)  // setjmp/C++ object destruction: handled as described above
#pragma warning(disable : 4324)  // jmp_buf is over-aligned; padding JpegError is fine
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <csetjmp>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // libjpeg needs FILE and size_t declared before jpeglib.h
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <jpeglib.h>
#include <png.h>
#include <tiffio.h>

module rawdev.io;

import rawdev.core;

namespace rawdev::io {

namespace {

using Bytes = std::vector<std::byte>;
using EncodeResult = std::expected<Bytes, ExportError>;

[[nodiscard]] std::unexpected<ExportError> export_failure(ExportErrorCode code, std::string message) {
  return std::unexpected<ExportError>(ExportError{.code = code, .message = std::move(message)});
}

[[nodiscard]] std::uint16_t to_u16(float v) noexcept {
  const float clamped = std::clamp(v, 0.0F, 1.0F);
  return static_cast<std::uint16_t>((clamped * 65535.0F) + 0.5F);
}

[[nodiscard]] std::uint8_t to_u8(float v) noexcept {
  const float clamped = std::clamp(v, 0.0F, 1.0F);
  return static_cast<std::uint8_t>((clamped * 255.0F) + 0.5F);
}

/// One interleaved RGB row of the planar image.
template <typename T, typename Convert>
void fill_row(const core::Image<float, 3>& image, std::size_t y, std::span<T> row, Convert convert) {
  const auto r = image.plane(0);
  const auto g = image.plane(1);
  const auto b = image.plane(2);
  for (std::size_t x = 0; x < image.width(); ++x) {
    row[(x * 3) + 0] = convert(r[y, x]);
    row[(x * 3) + 1] = convert(g[y, x]);
    row[(x * 3) + 2] = convert(b[y, x]);
  }
}

// ---------------------------------------------------------------------------
// JPEG
// ---------------------------------------------------------------------------

struct JpegError {
  jpeg_error_mgr base{};
  std::jmp_buf jump{};
  std::array<char, JMSG_LENGTH_MAX> message{};
};

void on_jpeg_error(j_common_ptr cinfo) {
  auto* error = reinterpret_cast<JpegError*>(cinfo->err);
  (*cinfo->err->format_message)(cinfo, error->message.data());
  std::longjmp(error->jump, 1);
}

void ignore_jpeg_message(j_common_ptr /*cinfo*/) {}

/// Runs libjpeg; returns false and fills message on failure.
bool run_jpeg(const core::Image<float, 3>& image, int quality, const Bytes& icc, std::vector<JSAMPLE>& row,
              unsigned char*& memory, unsigned long& memory_size, JpegError& error) {
  jpeg_compress_struct cinfo{};
  cinfo.err = jpeg_std_error(&error.base);
  error.base.error_exit = on_jpeg_error;
  error.base.output_message = ignore_jpeg_message;
  if (setjmp(error.jump) != 0) {
    jpeg_destroy_compress(&cinfo);
    return false;
  }
  jpeg_create_compress(&cinfo);
  jpeg_mem_dest(&cinfo, &memory, &memory_size);
  cinfo.image_width = static_cast<JDIMENSION>(image.width());
  cinfo.image_height = static_cast<JDIMENSION>(image.height());
  cinfo.input_components = 3;
  cinfo.in_color_space = JCS_RGB;
  jpeg_set_defaults(&cinfo);
  jpeg_set_quality(&cinfo, quality, TRUE);
  jpeg_start_compress(&cinfo, TRUE);
  jpeg_write_icc_profile(&cinfo, reinterpret_cast<const JOCTET*>(icc.data()), static_cast<unsigned int>(icc.size()));
  for (std::size_t y = 0; y < image.height(); ++y) {
    fill_row(image, y, std::span<JSAMPLE>{row}, to_u8);
    JSAMPROW rows[1] = {row.data()};
    jpeg_write_scanlines(&cinfo, rows, 1);
  }
  jpeg_finish_compress(&cinfo);
  jpeg_destroy_compress(&cinfo);
  return true;
}

[[nodiscard]] EncodeResult encode_jpeg(const core::Image<float, 3>& image, int quality) {
  const Bytes icc = srgb_icc_profile();
  std::vector<JSAMPLE> row(image.width() * 3);
  unsigned char* memory = nullptr;
  unsigned long memory_size = 0;
  JpegError error;
  const bool ok = run_jpeg(image, quality, icc, row, memory, memory_size, error);
  if (!ok) {
    std::free(memory);
    return export_failure(ExportErrorCode::EncodeFailed, std::string{"JPEG: "} + error.message.data());
  }
  Bytes out(memory_size);
  std::memcpy(out.data(), memory, memory_size);
  std::free(memory);
  return EncodeResult{std::in_place, std::move(out)};
}

// ---------------------------------------------------------------------------
// PNG
// ---------------------------------------------------------------------------

struct PngContext {
  Bytes* output = nullptr;
  std::array<char, 256> message{};
};

void on_png_error(png_structp png, png_const_charp text) {
  auto* context = static_cast<PngContext*>(png_get_error_ptr(png));
  std::snprintf(context->message.data(), context->message.size(), "%s", text);
  png_longjmp(png, 1);
}

void on_png_warning(png_structp /*png*/, png_const_charp /*text*/) {}

void on_png_write(png_structp png, png_bytep data, png_size_t length) {
  auto* context = static_cast<PngContext*>(png_get_io_ptr(png));
  const auto* bytes = reinterpret_cast<const std::byte*>(data);
  // No C++ exception may unwind through libpng's C frames: report running out
  // of memory through png_error, which longjmps to run_png's handler. The
  // longjmp happens after the catch block has been left.
  bool out_of_memory = false;
  try {
    context->output->insert(context->output->end(), bytes, bytes + length);
  } catch (const std::bad_alloc&) {
    out_of_memory = true;
  }
  if (out_of_memory) {
    png_error(png, "out of memory while writing the PNG");
  }
}

void on_png_flush(png_structp /*png*/) {}

bool run_png(const core::Image<float, 3>& image, const Bytes& icc, std::vector<png_byte>& row, PngContext& context) {
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &context, on_png_error, on_png_warning);
  if (png == nullptr) {
    std::snprintf(context.message.data(), context.message.size(), "cannot create the PNG writer");
    return false;
  }
  png_infop info = png_create_info_struct(png);
  if (info == nullptr || setjmp(png_jmpbuf(png)) != 0) {
    png_destroy_write_struct(&png, &info);
    return false;
  }
  png_set_write_fn(png, &context, on_png_write, on_png_flush);
  png_set_IHDR(png, info, static_cast<png_uint_32>(image.width()), static_cast<png_uint_32>(image.height()), 16,
               PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  png_set_iCCP(png, info, "sRGB", PNG_COMPRESSION_TYPE_BASE, reinterpret_cast<png_const_bytep>(icc.data()),
               static_cast<png_uint_32>(icc.size()));
  png_write_info(png, info);
  for (std::size_t y = 0; y < image.height(); ++y) {
    // PNG stores 16-bit samples big-endian.
    std::size_t i = 0;
    for (std::size_t c = 0; c < image.width() * 3; ++c) {
      const auto& plane = image.plane_data(c % 3);
      const std::uint16_t v = to_u16(plane[(y * image.width()) + (c / 3)]);
      row[i++] = static_cast<png_byte>(v >> 8U);
      row[i++] = static_cast<png_byte>(v & 0xFFU);
    }
    png_write_row(png, row.data());
  }
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
  return true;
}

[[nodiscard]] EncodeResult encode_png16(const core::Image<float, 3>& image) {
  const Bytes icc = srgb_icc_profile();
  std::vector<png_byte> row(image.width() * 3 * 2);
  Bytes out;
  PngContext context{.output = &out};
  if (!run_png(image, icc, row, context)) {
    return export_failure(ExportErrorCode::EncodeFailed, std::string{"PNG: "} + context.message.data());
  }
  return EncodeResult{std::in_place, std::move(out)};
}

// ---------------------------------------------------------------------------
// TIFF (in memory through TIFFClientOpenExt)
// ---------------------------------------------------------------------------

struct TiffMemory {
  Bytes data;
  std::size_t position = 0;
  std::string error;
};

tmsize_t tiff_read(thandle_t handle, void* buffer, tmsize_t size) {
  auto* memory = static_cast<TiffMemory*>(handle);
  const std::size_t available = memory->position < memory->data.size() ? memory->data.size() - memory->position : 0;
  const std::size_t count = std::min(available, static_cast<std::size_t>(size));
  std::memcpy(buffer, memory->data.data() + memory->position, count);
  memory->position += count;
  return static_cast<tmsize_t>(count);
}

tmsize_t tiff_write(thandle_t handle, void* buffer, tmsize_t size) {
  auto* memory = static_cast<TiffMemory*>(handle);
  const auto count = static_cast<std::size_t>(size);
  if (memory->position + count > memory->data.size()) {
    // No C++ exception may unwind through libtiff's C frames: a short write
    // makes libtiff report the error itself.
    try {
      memory->data.resize(memory->position + count);
    } catch (const std::bad_alloc&) {
      memory->error = "out of memory while writing the TIFF";
      return -1;
    }
  }
  std::memcpy(memory->data.data() + memory->position, buffer, count);
  memory->position += count;
  return size;
}

toff_t tiff_seek(thandle_t handle, toff_t offset, int whence) {
  auto* memory = static_cast<TiffMemory*>(handle);
  std::size_t base = 0;
  if (whence == SEEK_CUR) {
    base = memory->position;
  } else if (whence == SEEK_END) {
    base = memory->data.size();
  }
  memory->position = base + static_cast<std::size_t>(offset);
  return static_cast<toff_t>(memory->position);
}

int tiff_close(thandle_t /*handle*/) {
  return 0;
}

toff_t tiff_size(thandle_t handle) {
  return static_cast<toff_t>(static_cast<TiffMemory*>(handle)->data.size());
}

int tiff_map(thandle_t /*handle*/, void** /*base*/, toff_t* /*size*/) {
  return 0;
}

void tiff_unmap(thandle_t /*handle*/, void* /*base*/, toff_t /*size*/) {}

int tiff_error(TIFF* /*tiff*/, void* user_data, const char* module, const char* format, va_list args) {
  auto* memory = static_cast<TiffMemory*>(user_data);
  std::array<char, 512> text{};
  std::vsnprintf(text.data(), text.size(), format, args);
  memory->error = std::string{module != nullptr ? module : "libtiff"} + ": " + text.data();
  return 1;
}

int tiff_warning(TIFF* /*tiff*/, void* /*user_data*/, const char* /*module*/, const char* /*format*/,
                 va_list /*args*/) {
  return 1;
}

[[nodiscard]] EncodeResult encode_tiff16(const core::Image<float, 3>& image) {
  TiffMemory memory;
  TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
  TIFFOpenOptionsSetErrorHandlerExtR(options, tiff_error, &memory);
  TIFFOpenOptionsSetWarningHandlerExtR(options, tiff_warning, &memory);
  TIFF* tiff = TIFFClientOpenExt("memory", "w", &memory, tiff_read, tiff_write, tiff_seek, tiff_close, tiff_size,
                                 tiff_map, tiff_unmap, options);
  TIFFOpenOptionsFree(options);
  if (tiff == nullptr) {
    return export_failure(ExportErrorCode::EncodeFailed, "TIFF: " + memory.error);
  }

  const Bytes icc = srgb_icc_profile();
  const auto width = static_cast<std::uint32_t>(image.width());
  const auto height = static_cast<std::uint32_t>(image.height());
  bool ok = TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width) == 1 &&
            TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height) == 1 &&
            TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16) == 1 && TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3) == 1 &&
            TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) == 1 &&
            TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
            TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) == 1 &&
            TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE) == 1 &&
            TIFFSetField(tiff, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL) == 1 &&
            TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tiff, 0)) == 1 &&
            TIFFSetField(tiff, TIFFTAG_SOFTWARE, "RawDev") == 1 &&
            TIFFSetField(tiff, TIFFTAG_ICCPROFILE, static_cast<std::uint32_t>(icc.size()), icc.data()) == 1;

  std::vector<std::uint16_t> row(image.width() * 3);
  for (std::uint32_t y = 0; ok && y < height; ++y) {
    fill_row(image, y, std::span<std::uint16_t>{row}, to_u16);
    ok = TIFFWriteScanline(tiff, row.data(), y, 0) == 1;
  }
  ok = ok && TIFFFlush(tiff) == 1;
  TIFFClose(tiff);
  if (!ok) {
    return export_failure(ExportErrorCode::EncodeFailed, "TIFF: " + memory.error);
  }
  return EncodeResult{std::in_place, std::move(memory.data)};
}

}  // namespace

std::optional<ImageFormat> format_from_extension(const std::filesystem::path& path) {
  std::string extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(),
                         [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
  if (extension == ".jpg" || extension == ".jpeg") {
    return ImageFormat::Jpeg;
  }
  if (extension == ".png") {
    return ImageFormat::Png16;
  }
  if (extension == ".tif" || extension == ".tiff") {
    return ImageFormat::Tiff16;
  }
  return std::nullopt;
}

std::expected<std::vector<std::byte>, ExportError> encode_image(const core::Image<float, 3>& srgb,
                                                                const ExportOptions& options) {
  if (srgb.empty()) {
    return export_failure(ExportErrorCode::EmptyImage, "the image is empty");
  }
  try {
    switch (options.format) {
      case ImageFormat::Jpeg:
        if (options.jpeg_quality < 1 || options.jpeg_quality > 100) {
          return export_failure(ExportErrorCode::InvalidOptions, "JPEG quality must be between 1 and 100");
        }
        return encode_jpeg(srgb, options.jpeg_quality);
      case ImageFormat::Png16:
        return encode_png16(srgb);
      case ImageFormat::Tiff16:
        return encode_tiff16(srgb);
    }
  } catch (const std::bad_alloc&) {
    return export_failure(ExportErrorCode::EncodeFailed, "out of memory while encoding");
  }
  return export_failure(ExportErrorCode::InvalidOptions, "unknown image format");
}

std::expected<void, ExportError> export_image(const core::Image<float, 3>& srgb, const std::filesystem::path& path,
                                              const ExportOptions& options) {
  auto bytes = encode_image(srgb, options);
  if (!bytes) {
    return std::unexpected<ExportError>(std::move(bytes.error()));
  }
  std::ofstream file{path, std::ios::binary | std::ios::trunc};
  if (!file) {
    const std::u8string name = path.u8string();
    return export_failure(ExportErrorCode::WriteFailed, "cannot create " + std::string{name.begin(), name.end()});
  }
  file.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
  file.close();
  if (!file) {
    const std::u8string name = path.u8string();
    return export_failure(ExportErrorCode::WriteFailed, "cannot write " + std::string{name.begin(), name.end()});
  }
  return {};
}

}  // namespace rawdev::io
