// Tests of Image<T, Channels> and the overflow-safe size helpers of rawdev.core.

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>

import rawdev.core;

namespace {

using rawdev::core::checked_element_count;
using rawdev::core::Image;
using rawdev::core::ImageError;
using rawdev::core::PixelComponent;

constexpr std::size_t size_max = std::numeric_limits<std::size_t>::max();

static_assert(PixelComponent<float>);
static_assert(PixelComponent<std::uint16_t>);
static_assert(!PixelComponent<double>);
static_assert(!PixelComponent<int>);
static_assert(Image<float, 3>::channels == 3);

TEST(Image, DefaultIsEmpty) {
  const Image<float, 3> image;
  EXPECT_TRUE(image.empty());
  EXPECT_EQ(image.width(), 0U);
  EXPECT_EQ(image.height(), 0U);
}

TEST(Image, AllocatesPlanarStorage) {
  const Image<std::uint16_t, 3> image(5, 4, std::uint16_t{7});
  EXPECT_EQ(image.width(), 5U);
  EXPECT_EQ(image.height(), 4U);
  EXPECT_EQ(image.plane_size(), 20U);
  EXPECT_EQ(image.data().size(), 60U);
  for (const std::uint16_t value : image.data()) {
    EXPECT_EQ(value, 7U);
  }
}

TEST(Image, PlanesAreContiguousAndConsecutive) {
  Image<float, 3> image(4, 2);
  const auto all = image.data();
  EXPECT_EQ(image.plane_data(0).data(), all.data());
  EXPECT_EQ(image.plane_data(1).data(), all.data() + 8);
  EXPECT_EQ(image.plane_data(2).data(), all.data() + 16);
}

TEST(Image, PlaneViewSharesStorageWithoutCopy) {
  Image<float, 2> image(3, 2);
  auto view = image.plane(1);

  EXPECT_EQ(view.extent(0), 2U);  // rows
  EXPECT_EQ(view.extent(1), 3U);  // columns
  EXPECT_EQ(view.data_handle(), image.plane_data(1).data());

  view[1, 2] = 4.5F;
  EXPECT_FLOAT_EQ(image.plane_data(1)[(1 * 3) + 2], 4.5F);
  EXPECT_FLOAT_EQ(image.plane_data(0)[(1 * 3) + 2], 0.0F);
}

TEST(Image, ConstPlaneViewIsReadOnly) {
  const Image<std::uint16_t, 1> image(2, 2, std::uint16_t{3});
  const auto view = image.plane(0);
  static_assert(std::is_const_v<std::remove_reference_t<decltype(view[0, 0])>>);
  EXPECT_EQ((view[1, 1]), 3U);
}

TEST(Image, RejectsChannelOutOfRange) {
  Image<float, 3> image(2, 2);
  EXPECT_THROW((void)image.plane(3), std::out_of_range);
  EXPECT_THROW((void)image.plane_data(7), std::out_of_range);
}

TEST(Image, CreateReturnsImageForValidSize) {
  auto image = Image<float, 3>::create(8, 6, 1.0F);
  ASSERT_TRUE(image.has_value());
  EXPECT_EQ(image->width(), 8U);
  EXPECT_EQ(image->height(), 6U);
  EXPECT_FLOAT_EQ(image->plane_data(2).back(), 1.0F);
}

// Sizes in RAW headers are untrusted: width * height must not wrap around.
TEST(Image, CreateReportsOverflowOfWidthTimesHeight) {
  const auto image = Image<std::uint16_t, 1>::create(size_max / 2, 3);
  ASSERT_FALSE(image.has_value());
  EXPECT_EQ(image.error(), ImageError::SizeOverflow);
}

TEST(Image, CreateReportsOverflowOfChannelCount) {
  // width * height fits, but times 3 channels does not.
  const auto image = Image<float, 3>::create(size_max / 4, 2);
  ASSERT_FALSE(image.has_value());
  EXPECT_EQ(image.error(), ImageError::SizeOverflow);
}

TEST(Image, ConstructorThrowsOnOverflow) {
  EXPECT_THROW((Image<float, 1>(size_max, 2)), std::length_error);
}

TEST(CheckedElementCount, MultipliesWhenItFits) {
  EXPECT_EQ(checked_element_count(4, 3, 2), 24U);
  EXPECT_EQ(checked_element_count(0, size_max, 4), 0U);
  EXPECT_EQ(checked_element_count(size_max, 1, 1), size_max);
}

TEST(CheckedElementCount, DetectsWrapAround) {
  // (2^63 + 1) * 2 wraps to 2 on 64-bit; the check must catch it.
  const std::size_t half_plus_one = (size_max / 2) + 2;
  EXPECT_FALSE(checked_element_count(half_plus_one, 2, 1).has_value());
  EXPECT_FALSE(checked_element_count(size_max, size_max, 1).has_value());
  EXPECT_FALSE(checked_element_count(size_max / 2, 1, 3).has_value());
}

TEST(MakeView, RejectsSizesWhoseProductWraps) {
  std::vector<float> pixels(2);
  const std::size_t half_plus_one = (size_max / 2) + 2;
  EXPECT_THROW((void)rawdev::core::make_view(pixels, half_plus_one, 2), std::invalid_argument);
}

}  // namespace
