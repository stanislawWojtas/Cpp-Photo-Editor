// Checks the 2D mdspan view exported by rawdev.core.

#include <gtest/gtest.h>

#include <cstddef>
#include <stdexcept>
#include <vector>

import rawdev.core;

namespace {

using rawdev::core::ImageView;

TEST(MdspanView, HasRequestedExtents) {
  std::vector<float> pixels(3 * 5);
  const ImageView view = rawdev::core::make_view(pixels, 3, 5);

  EXPECT_EQ(view.rank(), 2U);
  EXPECT_EQ(view.extent(0), 3U);
  EXPECT_EQ(view.extent(1), 5U);
  EXPECT_EQ(view.size(), pixels.size());
}

TEST(MdspanView, IsRowMajorViewWithoutCopy) {
  std::vector<float> pixels(2 * 4, 0.0F);
  const ImageView view = rawdev::core::make_view(pixels, 2, 4);

  view[1, 2] = 7.0F;

  EXPECT_FLOAT_EQ(pixels[(1 * 4) + 2], 7.0F);
  EXPECT_EQ(view.data_handle(), pixels.data());
}

TEST(MdspanView, FillGradientWritesRowPlusColumn) {
  constexpr std::size_t height = 3;
  constexpr std::size_t width = 4;
  std::vector<float> pixels(height * width);
  const ImageView view = rawdev::core::make_view(pixels, height, width);

  rawdev::core::fill_gradient(view, 2.0F);

  for (std::size_t row = 0; row < height; ++row) {
    for (std::size_t col = 0; col < width; ++col) {
      EXPECT_FLOAT_EQ((view[row, col]), 2.0F * static_cast<float>(row + col));
    }
  }
}

TEST(MdspanView, SumOverConstView) {
  std::vector<float> pixels(2 * 3, 1.5F);
  const rawdev::core::ConstImageView view = rawdev::core::make_view(pixels, 2, 3);

  EXPECT_DOUBLE_EQ(rawdev::core::sum(view), 9.0);
}

TEST(MdspanView, RejectsMismatchedBuffer) {
  std::vector<float> pixels(5);
  EXPECT_THROW((void)rawdev::core::make_view(pixels, 2, 3), std::invalid_argument);
}

}  // namespace
