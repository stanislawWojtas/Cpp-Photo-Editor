// Tests of the hand-written TIFF/DNG compression scanner in rawdev.io.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include "support/tiff_builder.hpp"

import rawdev.io;

namespace {

using rawdev::io::detail::tiff_compressions;
using rawdev::test::TiffBuilder;

TEST(TiffScan, ReadsCompressionOfSingleIfd) {
  TiffBuilder tiff;
  tiff.add_short(256, 16);
  tiff.add_short(259, rawdev::io::detail::tiff_compression_jpeg_xl);
  const auto bytes = tiff.build();

  EXPECT_EQ(tiff_compressions(bytes), (std::vector<std::uint16_t>{52546}));
}

TEST(TiffScan, FollowsSubIfds) {
  // Main IFD (compression 1) with one SubIFD at offset 64 (compression 7).
  std::vector<std::byte> bytes(96, std::byte{0});
  const auto put = [&bytes](std::size_t at, std::uint32_t value, std::size_t size) {
    const auto encoded = TiffBuilder::le(value, size);
    std::copy(encoded.begin(), encoded.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
  };
  bytes[0] = std::byte{'I'};
  bytes[1] = std::byte{'I'};
  put(2, 42, 2);
  put(4, 8, 4);
  put(8, 2, 2);  // two entries
  put(10, 259, 2);
  put(12, 3, 2);
  put(14, 1, 4);
  put(18, 1, 2);
  put(22, 330, 2);
  put(24, 4, 2);
  put(26, 1, 4);
  put(30, 64, 4);  // single SubIFD offset stored inline
  put(34, 0, 4);   // no next IFD
  put(64, 1, 2);
  put(66, 259, 2);
  put(68, 3, 2);
  put(70, 1, 4);
  put(74, 7, 2);
  put(78, 0, 4);

  auto found = tiff_compressions(bytes);
  std::ranges::sort(found);
  EXPECT_EQ(found, (std::vector<std::uint16_t>{1, 7}));
}

TEST(TiffScan, ReadsBigEndianFiles) {
  const std::array<std::uint8_t, 26> raw{'M',  'M',  0, 42, 0, 0, 0, 8,                    // header
                                         0,    1,                                          // one entry
                                         0x01, 0x03, 0, 3,  0, 0, 0, 1, 0xCD, 0x42, 0, 0,  // 259 = 52546
                                         0,    0,    0, 0};
  std::vector<std::byte> bytes;
  for (const std::uint8_t b : raw) {
    bytes.push_back(std::byte{b});
  }
  EXPECT_EQ(tiff_compressions(bytes), (std::vector<std::uint16_t>{52546}));
}

TEST(TiffScan, IgnoresNonTiffData) {
  const std::vector<std::byte> empty;
  EXPECT_TRUE(tiff_compressions(empty).empty());

  std::vector<std::byte> noise(4096);
  std::mt19937 rng{1234};
  for (auto& b : noise) {
    b = static_cast<std::byte>(rng() & 0xFFU);
  }
  noise[0] = std::byte{'X'};
  EXPECT_TRUE(tiff_compressions(noise).empty());
}

TEST(TiffScan, SurvivesOffsetsOutsideTheBuffer) {
  TiffBuilder tiff;
  tiff.add_short(259, 7);
  auto bytes = tiff.build();
  // Point the next-IFD offset far past the end of the buffer.
  const auto next_at = static_cast<std::ptrdiff_t>(8 + 2 + 12);
  const auto far = TiffBuilder::le(0x7FFFFFF0U, 4);
  std::copy(far.begin(), far.end(), bytes.begin() + next_at);

  EXPECT_EQ(tiff_compressions(bytes), (std::vector<std::uint16_t>{7}));
}

TEST(TiffScan, StopsOnIfdLoops) {
  TiffBuilder tiff;
  tiff.add_short(259, 1);
  auto bytes = tiff.build();
  // Next-IFD offset points back to the first IFD.
  const auto loop = TiffBuilder::le(8, 4);
  std::copy(loop.begin(), loop.end(), bytes.begin() + 22);

  EXPECT_EQ(tiff_compressions(bytes), (std::vector<std::uint16_t>{1}));
}

TEST(TiffScan, HandlesEveryTruncationWithoutCrashing) {
  TiffBuilder tiff;
  tiff.add_short(256, 16);
  tiff.add_short(259, 52546);
  tiff.add_ascii(271, "Truncated maker");
  const auto full = tiff.build();
  for (std::size_t size = 0; size <= full.size(); ++size) {
    const std::vector<std::byte> prefix(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(size));
    (void)tiff_compressions(prefix);  // must not read out of bounds (checked under ASan)
  }
  SUCCEED();
}

TEST(TiffScan, ReadsCompressionStoredAsLong) {
  TiffBuilder tiff;
  tiff.add_long(259, rawdev::io::detail::tiff_compression_jpeg_xl);
  EXPECT_EQ(tiff_compressions(tiff.build()), (std::vector<std::uint16_t>{52546}));
}

TEST(TiffScan, CapsTheWorkQueueForHugeSubIfdLists) {
  // One IFD whose SubIFDs tag lists 100000 offsets, all pointing at itself.
  constexpr std::uint32_t offsets = 100000;
  std::vector<std::uint32_t> list(offsets, 8);
  TiffBuilder tiff;
  tiff.add_short(259, 1);
  tiff.add_longs(330, list);
  const auto bytes = tiff.build();
  EXPECT_EQ(tiff_compressions(bytes), (std::vector<std::uint16_t>{1}));
}

}  // namespace
