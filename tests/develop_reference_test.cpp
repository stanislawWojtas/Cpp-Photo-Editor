// End-to-end comparison with LibRaw's dcraw_process(), used only here as the
// reference implementation (the application never calls it).
//
// dcraw_process is configured to follow the same assumptions as RawDev's base
// pipeline: camera white balance, bilinear interpolation, sRGB primaries and
// sRGB transfer curve, no automatic brightening, highlights clipped, the
// white level taken from the metadata (no adjust_maximum heuristics).
//
// Thresholds were set after the first measurements (see min_psnr_db below).

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "support/test_data.hpp"
#include <libraw/libraw.h>

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;

namespace {

// First measurement (Windows MSVC, LibRaw 0.22.2), 16-bit output:
//   Panasonic RW2 74.6 dB, Sony ARW 81.5 dB, Nikon NEF 83.8 dB,
//   Canon CR3 80.8 dB, iPhone XS DNG 78.3 dB, iPhone 12 Pro ProRAW 83.7 dB.
// Stage 4 moved white balance after demosaicing (so demosaicing is cached
// once per file); only clipped highlights change: iPhone XS 70.7 dB, Sony
// 80.9 dB, Nikon 83.3 dB, the others unchanged.
// Fujifilm X-S10 RAF (X-Trans 6x6 tile, macOS, LibRaw 0.22.2): 66.2 dB; the
// border photosites, interpolated differently by dcraw, make most of the gap.
// The remaining difference comes from dcraw's integer arithmetic and its
// slightly different XYZ -> sRGB table. 60 dB means an RMS error of 0.1 %
// (a quarter of an 8-bit step): far below anything visible, yet any real
// mistake (wrong CFA phase, missing black level, swapped channels, wrong
// matrix normalisation) drops the PSNR to 15-35 dB.
constexpr double min_psnr_db = 60.0;
// Colour cast check: no channel may be brighter or darker than dcraw's on
// average by more than 0.1 % (measured: at most 0.013 %).
constexpr double max_mean_difference = 0.001;

struct Reference {
  std::size_t width = 0;
  std::size_t height = 0;
  std::vector<std::uint16_t> rgb;  // interleaved, 16-bit
};

[[nodiscard]] Reference develop_with_dcraw(const std::filesystem::path& path) {
  Reference result;
  auto raw = std::make_unique<LibRaw>();
  auto& p = raw->imgdata.params;
  p.use_camera_wb = 1;
  p.use_camera_matrix = 1;
  p.user_qual = 0;     // bilinear
  p.output_color = 1;  // sRGB
  p.output_bps = 16;
  p.gamm[0] = 1.0 / 2.4;
  p.gamm[1] = 12.92;
  p.no_auto_bright = 1;
  p.highlight = 0;  // clip
  p.adjust_maximum_thr = 0.0F;
  if (raw->open_file(path.string().c_str()) != LIBRAW_SUCCESS || raw->unpack() != LIBRAW_SUCCESS ||
      raw->dcraw_process() != LIBRAW_SUCCESS) {
    ADD_FAILURE() << "dcraw_process failed on " << path;
    return result;
  }
  int error = 0;
  libraw_processed_image_t* image = raw->dcraw_make_mem_image(&error);
  if (image == nullptr || image->bits != 16 || image->colors != 3) {
    ADD_FAILURE() << "dcraw_make_mem_image failed: " << error;
    LibRaw::dcraw_clear_mem(image);
    return result;
  }
  result.width = image->width;
  result.height = image->height;
  const auto* data = reinterpret_cast<const std::uint16_t*>(image->data);
  result.rgb.assign(data, data + (result.width * result.height * 3));
  LibRaw::dcraw_clear_mem(image);
  return result;
}

struct Comparison {
  double psnr = 0.0;
  std::array<double, 3> mean_difference{};  // ours - reference, per channel, [0, 1] scale
};

[[nodiscard]] Comparison compare(const rawdev::core::Image<float, 3>& ours, const Reference& reference) {
  Comparison result;
  double squared = 0.0;
  for (std::size_t c = 0; c < 3; ++c) {
    const auto plane = ours.plane_data(c);
    double difference = 0.0;
    for (std::size_t i = 0; i < plane.size(); ++i) {
      const double a = std::round(std::clamp(plane[i], 0.0F, 1.0F) * 65535.0) / 65535.0;
      const double b = reference.rgb[(i * 3) + c] / 65535.0;
      squared += (a - b) * (a - b);
      difference += a - b;
    }
    result.mean_difference[c] = difference / static_cast<double>(plane.size());
  }
  const double mse = squared / static_cast<double>(ours.plane_size() * 3);
  result.psnr = mse > 0.0 ? 10.0 * std::log10(1.0 / mse) : 99.0;
  return result;
}

struct Sample {
  const char* file;
  double min_psnr;
};

class DcrawReferenceTest : public ::testing::TestWithParam<Sample> {};

TEST_P(DcrawReferenceTest, MatchesDcrawProcess) {
  const auto path = rawdev::test::sample(GetParam().file);
  RAWDEV_REQUIRE_SAMPLE(path);

  const auto raw = rawdev::io::load_raw(path);
  ASSERT_TRUE(raw.has_value()) << raw.error().message;
  // dcraw does not remove hot pixels, so neither does this comparison.
  const auto ours = rawdev::pipeline::develop(*raw, {.remove_hot_pixels = false});
  ASSERT_TRUE(ours.has_value()) << ours.error().message;

  const Reference reference = develop_with_dcraw(path);
  ASSERT_EQ(ours->width(), reference.width);
  ASSERT_EQ(ours->height(), reference.height);

  const Comparison result = compare(*ours, reference);
  RecordProperty("psnr_db", std::to_string(result.psnr));
  std::cout << "[ PSNR     ] " << GetParam().file << ": " << result.psnr
            << " dB, mean difference R/G/B = " << result.mean_difference[0] << " / " << result.mean_difference[1]
            << " / " << result.mean_difference[2] << '\n';
  EXPECT_GE(result.psnr, GetParam().min_psnr);
  for (std::size_t c = 0; c < 3; ++c) {
    EXPECT_LT(std::abs(result.mean_difference[c]), max_mean_difference) << "channel " << c;
  }
}

INSTANTIATE_TEST_SUITE_P(
    Cameras, DcrawReferenceTest,
    ::testing::Values(Sample{"panasonic_dmc-lx7.rw2", min_psnr_db}, Sample{"sony_ilce-7s.arw", min_psnr_db},
                      Sample{"nikon_d3000.nef", min_psnr_db}, Sample{"canon_eos_r6.cr3", min_psnr_db},
                      Sample{"apple_iphone_xs_bayer.dng", min_psnr_db},
                      Sample{"apple_iphone_12_pro_proraw.dng", min_psnr_db},
                      Sample{"fujifilm_x-s10_xtrans.raf", min_psnr_db}),
    [](const auto& test) {
      std::string name = test.param.file;
      std::ranges::replace_if(name, [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) == 0; }, '_');
      return name;
    });

}  // namespace
