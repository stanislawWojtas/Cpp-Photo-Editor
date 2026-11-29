// Tests of rawdev::io::load_raw.
//
// Error paths use generated files and always run. Tests on real cameras use
// samples from raw.pixls.us (scripts/fetch_test_data.cmake) and compare
// RawDev's structures with what LibRaw itself reports for the same file.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#include "support/test_data.hpp"
#include "support/tiff_builder.hpp"
#include <libraw/libraw.h>

// Imports rawdev.io: after every other #include.
#include "support/xtrans.hpp"

import rawdev.core;
import rawdev.io;

namespace {

namespace fs = std::filesystem;
using rawdev::io::BayerData;
using rawdev::io::CfaColor;
using rawdev::io::LinearRgbData;
using rawdev::io::LoadErrorCode;
using rawdev::io::RawImage;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/// Temporary directory removed at the end of the test.
class TempDir {
 public:
  TempDir() {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    path_ = fs::temp_directory_path() / ("rawdev_test_" + std::string{info->test_suite_name()} + "_" + info->name());
    fs::remove_all(path_);
    fs::create_directories(path_);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  TempDir(TempDir&&) = delete;
  TempDir& operator=(TempDir&&) = delete;
  ~TempDir() {
    std::error_code ignored;
    fs::remove_all(path_, ignored);
  }

  [[nodiscard]] const fs::path& path() const { return path_; }

 private:
  fs::path path_;
};

[[nodiscard]] std::vector<std::byte> read_file(const fs::path& path) {
  std::ifstream file{path, std::ios::binary};
  std::vector<char> chars{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
  std::vector<std::byte> bytes(chars.size());
  std::ranges::transform(chars, bytes.begin(), [](char c) { return static_cast<std::byte>(c); });
  return bytes;
}

void write_file(const fs::path& path, std::span<const std::byte> bytes) {
  std::ofstream file{path, std::ios::binary};
  file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

[[nodiscard]] std::vector<std::byte> random_bytes(std::size_t size, unsigned seed) {
  std::vector<std::byte> bytes(size);
  std::mt19937 rng{seed};
  for (auto& b : bytes) {
    b = static_cast<std::byte>(rng() & 0xFFU);
  }
  return bytes;
}

/// Small 16x16 three-sample linear DNG whose strip is "compressed" with JPEG XL.
[[nodiscard]] std::vector<std::byte> jpeg_xl_dng() {
  rawdev::test::TiffBuilder tiff;
  tiff.add_long(254, 0);    // NewSubFileType: main image
  tiff.add_short(256, 16);  // ImageWidth
  tiff.add_short(257, 16);  // ImageLength
  tiff.add_short(258, 16);  // BitsPerSample
  tiff.add_short(259, rawdev::io::detail::tiff_compression_jpeg_xl);
  tiff.add_short(262, 34892);  // PhotometricInterpretation: LinearRaw
  tiff.add_ascii(271, "Apple");
  tiff.add_ascii(272, "iPhone 16 Pro");
  tiff.add_long(273, 0);    // StripOffsets, set below
  tiff.add_short(277, 3);   // SamplesPerPixel
  tiff.add_short(278, 16);  // RowsPerStrip
  tiff.add_long(279, 256);  // StripByteCounts
  const std::array<std::uint8_t, 4> dng_version{1, 7, 0, 0};
  tiff.add_bytes(50706, dng_version);
  tiff.add_ascii(50708, "Apple iPhone 16 Pro");
  tiff.set_strip(random_bytes(256, 7));
  tiff.set_long(273, tiff.strip_offset());
  return tiff.build();
}

/// GoogleTest-safe test name from a sample file name.
[[nodiscard]] std::string test_name(std::string name) {
  std::ranges::replace_if(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) == 0; }, '_');
  return name;
}

/// LibRaw with access to the declared position of the sensor data.
class ReferenceDecoder : public LibRaw {
 public:
  [[nodiscard]] std::int64_t raw_data_end() const {
    const auto& unpacker = libraw_internal_data.unpacker_data;
    return unpacker.data_offset > 0 && unpacker.data_size > 0 ? unpacker.data_offset + unpacker.data_size : 0;
  }
};

/// LibRaw opened directly on a sample, as the reference for comparisons.
[[nodiscard]] std::unique_ptr<LibRaw> open_reference(const fs::path& path) {
  auto raw = std::make_unique<LibRaw>();
  if (raw->open_file(path.string().c_str()) != LIBRAW_SUCCESS || raw->unpack() != LIBRAW_SUCCESS) {
    return nullptr;
  }
  return raw;
}

// ---------------------------------------------------------------------------
// Error paths (no samples needed)
// ---------------------------------------------------------------------------

TEST(LoadRaw, MissingFileIsFileNotFound) {
  const TempDir dir;
  const auto result = rawdev::io::load_raw(dir.path() / "does_not_exist.cr3");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code, LoadErrorCode::FileNotFound);
  EXPECT_NE(result.error().message.find("does_not_exist.cr3"), std::string::npos) << result.error().message;
}

TEST(LoadRaw, DirectoryIsReadFailed) {
  const TempDir dir;
  const auto result = rawdev::io::load_raw(dir.path());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code, LoadErrorCode::ReadFailed);
}

TEST(LoadRaw, EmptyFileIsCorrupt) {
  const TempDir dir;
  const auto path = dir.path() / "empty.dng";
  write_file(path, {});
  const auto result = rawdev::io::load_raw(path);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code, LoadErrorCode::CorruptFile);
}

TEST(LoadRaw, RandomBytesAreUnsupportedFormat) {
  const TempDir dir;
  for (const unsigned seed : {1U, 2U, 3U, 42U}) {
    const auto path = dir.path() / ("noise_" + std::to_string(seed) + ".nef");
    write_file(path, random_bytes(64 * 1024, seed));
    const auto result = rawdev::io::load_raw(path);
    ASSERT_FALSE(result.has_value()) << "seed " << seed;
    EXPECT_EQ(result.error().code, LoadErrorCode::UnsupportedFormat) << result.error().message;
  }
}

TEST(LoadRaw, UnicodePathIsHandled) {
  const TempDir dir;
  const auto path = dir.path() / fs::path{u8"zdjęcie_źródłowe.dng"};
  write_file(path, random_bytes(1024, 5));
  const auto result = rawdev::io::load_raw(path);
  ASSERT_FALSE(result.has_value());
  // The file was found and read: the failure is about its content.
  EXPECT_EQ(result.error().code, LoadErrorCode::UnsupportedFormat) << result.error().message;
}

TEST(LoadRaw, JpegXlDngIsUnsupportedCompression) {
  const auto bytes = jpeg_xl_dng();
  ASSERT_FALSE(rawdev::io::detail::tiff_compressions(bytes).empty());
  const auto result = rawdev::io::load_raw_from_memory(bytes, "proraw_jxl.dng");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code, LoadErrorCode::UnsupportedCompression) << result.error().message;
  EXPECT_NE(result.error().message.find("JPEG XL"), std::string::npos) << result.error().message;
}

TEST(LoadRaw, ErrorCodesHaveReadableNames) {
  for (const auto code : {LoadErrorCode::FileNotFound, LoadErrorCode::ReadFailed, LoadErrorCode::UnsupportedFormat,
                          LoadErrorCode::UnsupportedSensor, LoadErrorCode::UnsupportedCompression,
                          LoadErrorCode::CorruptFile, LoadErrorCode::OutOfMemory}) {
    EXPECT_NE(rawdev::io::to_string(code), "unknown error");
  }
}

TEST(CfaPattern, BayerTileRepeatsEveryTwoAndXTransEverySixPixels) {
  using rawdev::io::CfaColor;
  const rawdev::io::CfaPattern rggb{{CfaColor::Red, CfaColor::Green, CfaColor::Green2, CfaColor::Blue}};
  EXPECT_TRUE(rggb.is_bayer());
  EXPECT_EQ(rggb.at(2, 3), CfaColor::Green);  // same as (0, 1)
  EXPECT_EQ(rggb.at(5, 5), CfaColor::Blue);
  EXPECT_EQ(rggb.name(), "RGGB");

  const auto xtrans = rawdev::test::xtrans_pattern();
  EXPECT_FALSE(xtrans.is_bayer());
  EXPECT_EQ(xtrans.name(), "X-Trans");
  EXPECT_EQ(xtrans.at(0, 2), CfaColor::Red);
  EXPECT_EQ(xtrans.at(6, 8), CfaColor::Red);  // the 6 x 6 tile repeats
  EXPECT_EQ(xtrans.at(5, 1), CfaColor::Blue);
  EXPECT_EQ(xtrans.at(11, 7), CfaColor::Blue);
}

TEST(LoadRaw, ReportsLibRawVersion) {
  EXPECT_FALSE(rawdev::io::libraw_version().empty());
}

// ---------------------------------------------------------------------------
// Real samples
// ---------------------------------------------------------------------------

struct BayerSample {
  const char* file;
  const char* make;  // LibRaw normalised make
};

class BayerSampleTest : public ::testing::TestWithParam<BayerSample> {};

TEST_P(BayerSampleTest, MatchesLibRawReference) {
  const auto path = rawdev::test::sample(GetParam().file);
  RAWDEV_REQUIRE_SAMPLE(path);

  const auto loaded = rawdev::io::load_raw(path);
  ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
  const RawImage& image = *loaded;
  ASSERT_TRUE(image.is_bayer());

  const auto reference = open_reference(path);
  ASSERT_NE(reference, nullptr);
  const auto& sizes = reference->imgdata.sizes;
  const auto& color = reference->imgdata.color;
  const auto& meta = image.metadata;

  // Camera.
  EXPECT_EQ(meta.camera.normalized_make, GetParam().make);
  EXPECT_EQ(meta.camera.make, std::string{reference->imgdata.idata.make});
  EXPECT_EQ(meta.camera.model, std::string{reference->imgdata.idata.model});

  // Dimensions.
  EXPECT_EQ(meta.size.width, sizes.width);
  EXPECT_EQ(meta.size.height, sizes.height);
  EXPECT_EQ(meta.size.raw_width, sizes.raw_width);
  EXPECT_EQ(meta.size.raw_height, sizes.raw_height);
  EXPECT_EQ(meta.size.top_margin, sizes.top_margin);
  EXPECT_EQ(meta.size.left_margin, sizes.left_margin);

  // Black and white levels.
  EXPECT_EQ(meta.black.common, color.black);
  for (std::size_t c = 0; c < 4; ++c) {
    EXPECT_EQ(meta.black.per_channel[c], color.cblack[c]) << "channel " << c;
  }
  EXPECT_EQ(meta.white_level, color.maximum);
  EXPECT_GT(meta.white_level, meta.black.common);

  // White balance and colour matrix.
  ASSERT_TRUE(meta.white_balance.as_shot.has_value());
  for (std::size_t c = 0; c < 3; ++c) {
    EXPECT_FLOAT_EQ((*meta.white_balance.as_shot)[c], color.cam_mul[c]);
  }
  // LibRaw's cam_xyz is used when present; otherwise (many DNGs) the matrix
  // comes from the DNG ColorMatrix tags.
  const bool has_cam_xyz = std::ranges::any_of(
      color.cam_xyz, [](const auto& row) { return std::ranges::any_of(row, [](float v) { return v != 0.0F; }); });
  for (std::size_t row = 0; row < 3; ++row) {
    for (std::size_t col = 0; col < 3; ++col) {
      if (has_cam_xyz) {
        EXPECT_DOUBLE_EQ(meta.color.xyz_to_camera[row][col], static_cast<double>(color.cam_xyz[row][col]));
      } else {
        const bool from_dng = std::ranges::any_of(color.dng_color, [&](const auto& dng) {
          return static_cast<double>(dng.colormatrix[row][col]) == meta.color.xyz_to_camera[row][col];
        });
        EXPECT_TRUE(from_dng) << "matrix element " << row << ',' << col;
      }
    }
  }
  ASSERT_TRUE(meta.color.camera_to_xyz.has_value());
  const auto product = rawdev::core::multiply(*meta.color.camera_to_xyz, meta.color.xyz_to_camera);
  for (std::size_t i = 0; i < 3; ++i) {
    EXPECT_NEAR(product[i][i], 1.0, 1e-9);
  }

  // CFA pattern and pixel data.
  const auto& bayer = std::get<BayerData>(image.data);
  for (std::size_t row = 0; row < 4; ++row) {
    for (std::size_t col = 0; col < 4; ++col) {
      EXPECT_EQ(static_cast<int>(bayer.cfa.at(row, col)),
                reference->COLOR(static_cast<int>(row), static_cast<int>(col)))
          << "at " << row << ',' << col;
    }
  }
  const std::string cfa_name = bayer.cfa.name();
  EXPECT_EQ(std::ranges::count(cfa_name, 'G'), 2) << cfa_name;
  EXPECT_EQ(std::ranges::count(cfa_name, 'R'), 1) << cfa_name;

  ASSERT_EQ(bayer.mosaic.width(), sizes.width);
  ASSERT_EQ(bayer.mosaic.height(), sizes.height);
  const auto mosaic = bayer.mosaic.plane(0);
  const std::size_t pitch = sizes.raw_pitch / sizeof(std::uint16_t);
  const std::size_t height = sizes.height;
  const std::size_t width = sizes.width;
  const std::array<std::array<std::size_t, 2>, 4> probes{
      {{0U, 0U}, {height / 2, width / 3}, {height - 1, width - 1}, {17U, 23U}}};
  for (const auto& [y, x] : probes) {
    const std::uint16_t expected =
        reference->imgdata.rawdata.raw_image[((y + sizes.top_margin) * pitch) + x + sizes.left_margin];
    EXPECT_EQ((mosaic[y, x]), expected) << "pixel " << y << ',' << x;
  }
}

INSTANTIATE_TEST_SUITE_P(Cameras, BayerSampleTest,
                         ::testing::Values(BayerSample{"panasonic_dmc-lx7.rw2", "Panasonic"},
                                           BayerSample{"canon_eos_r6.cr3", "Canon"},
                                           BayerSample{"sony_ilce-7s.arw", "Sony"},
                                           BayerSample{"apple_iphone_xs_bayer.dng", "Apple"},
                                           BayerSample{"nikon_d3000.nef", "Nikon"}),
                         [](const auto& test) { return test_name(test.param.file); });

TEST(LoadRawSamples, IphoneBayerDngIsDetectedAsBayer) {
  const auto path = rawdev::test::sample("apple_iphone_xs_bayer.dng");
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto image = rawdev::io::load_raw(path);
  ASSERT_TRUE(image.has_value()) << image.error().message;
  EXPECT_TRUE(image->is_bayer());
  EXPECT_NE(image->metadata.dng_version, 0U);
}

TEST(LoadRawSamples, AppleProRawIsDetectedAsLinearRgb) {
  const auto path = rawdev::test::sample("apple_iphone_12_pro_proraw.dng");
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto image = rawdev::io::load_raw(path);
  ASSERT_TRUE(image.has_value()) << image.error().message;
  ASSERT_TRUE(image->is_linear_rgb());
  EXPECT_NE(image->metadata.dng_version, 0U);
  EXPECT_EQ(image->metadata.camera.normalized_make, "Apple");

  const auto& rgb = std::get<LinearRgbData>(image->data).pixels;
  EXPECT_EQ(rgb.width(), image->metadata.size.width);
  EXPECT_EQ(rgb.height(), image->metadata.size.height);
  // Linear data is not all black: the centre has signal in every channel.
  for (std::size_t c = 0; c < 3; ++c) {
    const auto plane = rgb.plane(c);
    EXPECT_GT((plane[rgb.height() / 2, rgb.width() / 2]), 0U) << "channel " << c;
  }
}

TEST(LoadRawSamples, XTransLoadsWithItsSixBySixTile) {
  const auto path = rawdev::test::sample("fujifilm_x-s10_xtrans.raf");
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto image = rawdev::io::load_raw(path);
  ASSERT_TRUE(image.has_value()) << image.error().message;
  ASSERT_TRUE(image->is_bayer());  // a colour filter mosaic, not linear RGB
  const auto& mosaic = std::get<rawdev::io::BayerData>(image->data);
  EXPECT_EQ(mosaic.cfa.period, 6U);
  EXPECT_EQ(mosaic.cfa.name(), "X-Trans");
  EXPECT_EQ(mosaic.mosaic.width(), image->metadata.size.width);

  // The tile matches LibRaw's colour of every photosite of the active area.
  LibRaw reference;
  ASSERT_EQ(reference.open_file(path.string().c_str()), LIBRAW_SUCCESS);
  for (int row = 0; row < 12; ++row) {
    for (int col = 0; col < 12; ++col) {
      EXPECT_EQ(static_cast<int>(mosaic.cfa.at(static_cast<std::size_t>(row), static_cast<std::size_t>(col))),
                reference.COLOR(row, col))
          << row << ", " << col;
    }
  }
  // X-Trans: every aligned 3 x 3 block holds 2 red, 5 green and 2 blue.
  for (std::size_t block = 0; block < 4; ++block) {
    std::array<int, 3> count{};
    for (std::size_t i = 0; i < 9; ++i) {
      ++count[static_cast<std::size_t>(mosaic.cfa.at((3 * (block / 2)) + (i / 3), (3 * (block % 2)) + (i % 3)))];
    }
    EXPECT_EQ(count, (std::array<int, 3>{2, 5, 2})) << "block " << block;
  }
}

class TruncatedSampleTest : public ::testing::TestWithParam<const char*> {};

TEST_P(TruncatedSampleTest, TruncatedFileIsCorrupt) {
  const auto path = rawdev::test::sample(GetParam());
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto bytes = read_file(path);
  for (const double fraction : {0.5, 0.9}) {
    const auto size = static_cast<std::size_t>(static_cast<double>(bytes.size()) * fraction);
    const std::span<const std::byte> prefix{bytes.data(), size};
    const auto result = rawdev::io::load_raw_from_memory(prefix, GetParam());
    ASSERT_FALSE(result.has_value()) << "a file cut to " << fraction << " of its size loaded without error";
    EXPECT_EQ(result.error().code, LoadErrorCode::CorruptFile) << result.error().message;
  }
}

INSTANTIATE_TEST_SUITE_P(Cameras, TruncatedSampleTest,
                         ::testing::Values("panasonic_dmc-lx7.rw2", "canon_eos_r6.cr3", "sony_ilce-7s.arw",
                                           "apple_iphone_xs_bayer.dng", "nikon_d3000.nef", "fujifilm_x-s10_xtrans.raf"),
                         [](const auto& test) { return test_name(test.param); });

// A valid file whose sensor data is the very last thing in it must load:
// decoders that prefetch past the end are not a sign of truncation.
class TrimmedSampleTest : public ::testing::TestWithParam<const char*> {};

TEST_P(TrimmedSampleTest, FileEndingRightAfterSensorDataLoads) {
  const auto path = rawdev::test::sample(GetParam());
  RAWDEV_REQUIRE_SAMPLE(path);
  const auto bytes = read_file(path);

  ReferenceDecoder reference;
  ASSERT_EQ(reference.open_buffer(bytes.data(), bytes.size()), LIBRAW_SUCCESS);
  const std::int64_t end = reference.raw_data_end();
  const auto full = rawdev::io::load_raw_from_memory(bytes, GetParam());
  if (end <= 0 || end >= static_cast<std::int64_t>(bytes.size())) {
    // The sensor data already ends at EOF (or its size is undeclared, as in
    // RW2, whose reader loads 0x4000-byte pages): the untouched file is the case.
    EXPECT_TRUE(full.has_value()) << full.error().message;
    return;
  }

  const std::span<const std::byte> trimmed{bytes.data(), static_cast<std::size_t>(end)};
  const auto cut = rawdev::io::load_raw_from_memory(trimmed, GetParam());
  ASSERT_TRUE(full.has_value()) << full.error().message;
  ASSERT_TRUE(cut.has_value()) << cut.error().message;

  const auto& a = std::get<BayerData>(full->data).mosaic;
  const auto& b = std::get<BayerData>(cut->data).mosaic;
  ASSERT_EQ(a.data().size(), b.data().size());
  EXPECT_TRUE(std::ranges::equal(a.data(), b.data()));
}

// Only formats whose declared data block (data_offset + data_size) is the whole
// sensor data. For CR3 and tiled DNG LibRaw's data_size covers one track or
// tile list, so trimming there would cut real image data.
INSTANTIATE_TEST_SUITE_P(Cameras, TrimmedSampleTest,
                         ::testing::Values("panasonic_dmc-lx7.rw2", "sony_ilce-7s.arw", "nikon_d3000.nef"),
                         [](const auto& test) { return test_name(test.param); });

}  // namespace
