// Implementation unit of rawdev.core.

module;

#include <cstddef>
#include <expected>
#include <span>
#include <stdexcept>

#include "rawdev/core/mdspan.hpp"

module rawdev.core;

namespace rawdev::core {

ImageView make_view(std::span<float> buffer, std::size_t height, std::size_t width) {
  const auto count = checked_element_count(width, height, 1);
  if (!count || buffer.size() != *count) {
    throw std::invalid_argument("make_view: buffer size does not match height * width");
  }
  return ImageView{buffer.data(), height, width};
}

void fill_gradient(ImageView view, float value) noexcept {
  for (std::size_t row = 0; row < view.extent(0); ++row) {
    for (std::size_t col = 0; col < view.extent(1); ++col) {
      view[row, col] = value * static_cast<float>(row + col);
    }
  }
}

double sum(ConstImageView view) noexcept {
  double total = 0.0;
  for (std::size_t row = 0; row < view.extent(0); ++row) {
    for (std::size_t col = 0; col < view.extent(1); ++col) {
      total += static_cast<double>(view[row, col]);
    }
  }
  return total;
}

}  // namespace rawdev::core
