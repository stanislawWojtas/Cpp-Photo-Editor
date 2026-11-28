// Export tests: every format is decoded again with its reference library
// (libjpeg-turbo, libpng, libtiff) to check size, pixel values, bit depth and
// the embedded ICC profile.

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>  // before jpeglib.h
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <jpeglib.h>
#include <png.h>
#include <tiffio.h>

import rawdev.core;
import rawdev.io;

namespace {

namespace fs = std::filesystem;
using rawdev::io::ExportOptions;
using rawdev::io::ImageFormat;
using RgbImage = rawdev::core::Image<float, 3>;

/// Gradient test image: red grows to the right, green downwards, blue constant.
[[nodiscard]] RgbImage gradient(std::size_t w, std::size_t h) {
  RgbImage image(w, h);
  auto r = image.plane(0);
  auto g = image.plane(1);
  auto b = image.plane(2);
  for (std::size_t y = 0; y < h; ++y) {
    for (std::size_t x = 0; x < w; ++x) {
      r[y, x] = static_cast<float>(x) / static_cast<float>(w - 1);
      g[y, x] = static_cast<float>(y) / static_cast<float>(h - 1);
      b[y, x] = 0.25F;
    }
  }
  return image;
}

struct Decoded {
  std::size_t width = 0;
  std::size_t height = 0;
  int bits = 0;
  std::vector<std::uint16_t> rgb;  // interleaved
  std::vector<std::byte> icc;
};

[[nodiscard]] std::uint16_t expected16(float v) {
  return static_cast<std::uint16_t>((v * 65535.0F) + 0.5F);
}

// --- libpng reader ---------------------------------------------------------

struct PngSource {
  const std::vector<std::byte>* bytes;
  std::size_t position = 0;
};

void png_read_memory(png_structp png, png_bytep out, png_size_t length) {
  auto* source = static_cast<PngSource*>(png_get_io_ptr(png));
  std::memcpy(out, source->bytes->data() + source->position, length);
  source->position += length;
}

[[nodiscard]] Decoded decode_png(const std::vector<std::byte>& bytes) {
  Decoded result;
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(png);
  PngSource source{&bytes};
  png_set_read_fn(png, &source, png_read_memory);
  png_read_info(png, info);
  result.width = png_get_image_width(png, info);
  result.height = png_get_image_height(png, info);
  result.bits = png_get_bit_depth(png, info);
  png_charp name = nullptr;
  int compression = 0;
  png_bytep profile = nullptr;
  png_uint_32 profile_size = 0;
  if (png_get_iCCP(png, info, &name, &compression, &profile, &profile_size) != 0) {
    const auto* p = reinterpret_cast<const std::byte*>(profile);
    result.icc.assign(p, p + profile_size);
  }
  std::vector<png_byte> row(png_get_rowbytes(png, info));
  for (std::size_t y = 0; y < result.height; ++y) {
    png_read_row(png, row.data(), nullptr);
    for (std::size_t i = 0; i < result.width * 3; ++i) {
      result.rgb.push_back(static_cast<std::uint16_t>((row[2 * i] << 8U) | row[(2 * i) + 1]));
    }
  }
  png_destroy_read_struct(&png, &info, nullptr);
  return result;
}

// --- libtiff reader --------------------------------------------------------

[[nodiscard]] Decoded decode_tiff(const fs::path& path) {
  Decoded result;
  TIFF* tiff = TIFFOpen(path.string().c_str(), "r");
  if (tiff == nullptr) {
    ADD_FAILURE() << "libtiff cannot open " << path;
    return result;
  }
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint16_t bits = 0;
  TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width);
  TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height);
  TIFFGetField(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
  result.width = width;
  result.height = height;
  result.bits = bits;
  std::uint32_t icc_size = 0;
  void* icc = nullptr;
  if (TIFFGetField(tiff, TIFFTAG_ICCPROFILE, &icc_size, &icc) == 1) {
    const auto* p = static_cast<const std::byte*>(icc);
    result.icc.assign(p, p + icc_size);
  }
  std::vector<std::uint16_t> row(static_cast<std::size_t>(width) * 3);
  for (std::uint32_t y = 0; y < height; ++y) {
    TIFFReadScanline(tiff, row.data(), y, 0);
    result.rgb.insert(result.rgb.end(), row.begin(), row.end());
  }
  TIFFClose(tiff);
  return result;
}

// --- libjpeg reader --------------------------------------------------------

[[nodiscard]] Decoded decode_jpeg(const std::vector<std::byte>& bytes) {
  Decoded result;
  jpeg_decompress_struct cinfo{};
  jpeg_error_mgr error{};
  cinfo.err = jpeg_std_error(&error);
  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, reinterpret_cast<const unsigned char*>(bytes.data()), static_cast<unsigned long>(bytes.size()));
  jpeg_save_markers(&cinfo, JPEG_APP0 + 2, 0xFFFF);
  jpeg_read_header(&cinfo, TRUE);
  JOCTET* icc = nullptr;
  unsigned int icc_size = 0;
  if (jpeg_read_icc_profile(&cinfo, &icc, &icc_size) != 0) {
    const auto* p = reinterpret_cast<const std::byte*>(icc);
    result.icc.assign(p, p + icc_size);
    std::free(icc);
  }
  jpeg_start_decompress(&cinfo);
  result.width = cinfo.output_width;
  result.height = cinfo.output_height;
  result.bits = 8;
  std::vector<JSAMPLE> row(static_cast<std::size_t>(cinfo.output_width) * 3);
  while (cinfo.output_scanline < cinfo.output_height) {
    JSAMPROW rows[1] = {row.data()};
    jpeg_read_scanlines(&cinfo, rows, 1);
    for (const JSAMPLE v : row) {
      result.rgb.push_back(v);
    }
  }
  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);
  return result;
}

void expect_srgb_profile(const std::vector<std::byte>& icc) {
  ASSERT_EQ(icc, rawdev::io::srgb_icc_profile());
}

// ---------------------------------------------------------------------------

TEST(IccProfile, HasAValidHeaderAndTagTable) {
  const auto icc = rawdev::io::srgb_icc_profile();
  const auto u32 = [&icc](std::size_t at) {
    return (std::to_integer<std::uint32_t>(icc[at]) << 24U) | (std::to_integer<std::uint32_t>(icc[at + 1]) << 16U) |
           (std::to_integer<std::uint32_t>(icc[at + 2]) << 8U) | std::to_integer<std::uint32_t>(icc[at + 3]);
  };
  const auto sig = [&icc](std::size_t at) { return std::string{reinterpret_cast<const char*>(icc.data()) + at, 4}; };

  ASSERT_GE(icc.size(), 128U + 4U);
  EXPECT_EQ(u32(0), icc.size());
  EXPECT_EQ(sig(12), "mntr");
  EXPECT_EQ(sig(16), "RGB ");
  EXPECT_EQ(sig(20), "XYZ ");
  EXPECT_EQ(sig(36), "acsp");
  const std::uint32_t tags = u32(128);
  EXPECT_EQ(tags, 9U);
  for (std::uint32_t i = 0; i < tags; ++i) {
    const std::size_t entry = 132 + (i * 12);
    const std::uint32_t offset = u32(entry + 4);
    const std::uint32_t size = u32(entry + 8);
    EXPECT_EQ(offset % 4, 0U) << sig(entry);
    EXPECT_LE(offset + size, icc.size()) << sig(entry);
  }
}

TEST(Export, FormatFromExtension) {
  EXPECT_EQ(rawdev::io::format_from_extension("a.JPG"), ImageFormat::Jpeg);
  EXPECT_EQ(rawdev::io::format_from_extension("a.jpeg"), ImageFormat::Jpeg);
  EXPECT_EQ(rawdev::io::format_from_extension("dir/a.Png"), ImageFormat::Png16);
  EXPECT_EQ(rawdev::io::format_from_extension("a.tif"), ImageFormat::Tiff16);
  EXPECT_EQ(rawdev::io::format_from_extension("a.TIFF"), ImageFormat::Tiff16);
  EXPECT_FALSE(rawdev::io::format_from_extension("a.bmp").has_value());
}

TEST(Export, Png16RoundTrip) {
  const auto image = gradient(37, 21);
  const auto bytes = rawdev::io::encode_image(image, {.format = ImageFormat::Png16});
  ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
  const auto decoded = decode_png(*bytes);
  EXPECT_EQ(decoded.width, 37U);
  EXPECT_EQ(decoded.height, 21U);
  EXPECT_EQ(decoded.bits, 16);
  expect_srgb_profile(decoded.icc);
  ASSERT_EQ(decoded.rgb.size(), 37U * 21U * 3U);
  for (std::size_t y = 0; y < 21; ++y) {
    for (std::size_t x = 0; x < 37; ++x) {
      for (std::size_t c = 0; c < 3; ++c) {
        ASSERT_EQ(decoded.rgb[(((y * 37) + x) * 3) + c], expected16(image.plane(c)[y, x])) << x << ',' << y;
      }
    }
  }
}

TEST(Export, Tiff16RoundTripThroughFile) {
  const auto image = gradient(40, 30);
  const auto path = fs::temp_directory_path() / "rawdev_export_test.tif";
  const auto written = rawdev::io::export_image(image, path, {.format = ImageFormat::Tiff16});
  ASSERT_TRUE(written.has_value()) << written.error().message;
  const auto decoded = decode_tiff(path);
  fs::remove(path);
  EXPECT_EQ(decoded.width, 40U);
  EXPECT_EQ(decoded.height, 30U);
  EXPECT_EQ(decoded.bits, 16);
  expect_srgb_profile(decoded.icc);
  ASSERT_EQ(decoded.rgb.size(), 40U * 30U * 3U);
  for (std::size_t y = 0; y < 30; ++y) {
    for (std::size_t x = 0; x < 40; ++x) {
      for (std::size_t c = 0; c < 3; ++c) {
        ASSERT_EQ(decoded.rgb[(((y * 40) + x) * 3) + c], expected16(image.plane(c)[y, x])) << x << ',' << y;
      }
    }
  }
}

TEST(Export, JpegRoundTripIsClose) {
  const auto image = gradient(64, 48);
  const auto bytes = rawdev::io::encode_image(image, {.format = ImageFormat::Jpeg, .jpeg_quality = 95});
  ASSERT_TRUE(bytes.has_value()) << bytes.error().message;
  const auto decoded = decode_jpeg(*bytes);
  EXPECT_EQ(decoded.width, 64U);
  EXPECT_EQ(decoded.height, 48U);
  expect_srgb_profile(decoded.icc);
  ASSERT_EQ(decoded.rgb.size(), 64U * 48U * 3U);
  double error = 0.0;
  for (std::size_t y = 0; y < 48; ++y) {
    for (std::size_t x = 0; x < 64; ++x) {
      for (std::size_t c = 0; c < 3; ++c) {
        error += std::abs(decoded.rgb[(((y * 64) + x) * 3) + c] - (image.plane(c)[y, x] * 255.0F));
      }
    }
  }
  EXPECT_LT(error / (64.0 * 48.0 * 3.0), 2.0) << "mean absolute error in 8-bit steps";
}

TEST(Export, HigherJpegQualityGivesLargerFiles) {
  const auto image = gradient(64, 64);
  const auto low = rawdev::io::encode_image(image, {.format = ImageFormat::Jpeg, .jpeg_quality = 20});
  const auto high = rawdev::io::encode_image(image, {.format = ImageFormat::Jpeg, .jpeg_quality = 98});
  ASSERT_TRUE(low && high);
  EXPECT_LT(low->size(), high->size());
}

TEST(Export, ReportsErrors) {
  const RgbImage empty;
  const auto no_pixels = rawdev::io::encode_image(empty, {.format = ImageFormat::Png16});
  ASSERT_FALSE(no_pixels.has_value());
  EXPECT_EQ(no_pixels.error().code, rawdev::io::ExportErrorCode::EmptyImage);

  const auto bad_quality = rawdev::io::encode_image(gradient(4, 4), {.format = ImageFormat::Jpeg, .jpeg_quality = 0});
  ASSERT_FALSE(bad_quality.has_value());
  EXPECT_EQ(bad_quality.error().code, rawdev::io::ExportErrorCode::InvalidOptions);

  const auto bad_path = rawdev::io::export_image(gradient(4, 4), fs::temp_directory_path() / "no_such_dir" / "x.png",
                                                 {.format = ImageFormat::Png16});
  ASSERT_FALSE(bad_path.has_value());
  EXPECT_EQ(bad_path.error().code, rawdev::io::ExportErrorCode::WriteFailed);
}

TEST(Export, ClampsOutOfRangeValues) {
  RgbImage image(2, 1);
  image.plane(0)[0, 0] = -1.0F;
  image.plane(0)[0, 1] = 5.0F;
  const auto bytes = rawdev::io::encode_image(image, {.format = ImageFormat::Png16});
  ASSERT_TRUE(bytes.has_value());
  const auto decoded = decode_png(*bytes);
  EXPECT_EQ(decoded.rgb[0], 0U);
  EXPECT_EQ(decoded.rgb[3], 65535U);
}

}  // namespace
