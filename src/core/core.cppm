// Primary module interface of rawdev.core.
//
// Re-exports the image buffer (:image) and 3x3 matrix (:matrix) partitions
// and keeps the stage 1 helpers for single float planes.

module;

#include <cstddef>
#include <span>
#include <string_view>

#include "rawdev/core/mdspan.hpp"

export module rawdev.core;

export import :image;
export import :matrix;
export import :region;

export namespace rawdev::core {

/// Semantic version of the RawDev core library.
[[nodiscard]] constexpr std::string_view version() noexcept {
  return "0.1.0";
}

/// Name of the mdspan implementation selected at build time ("std" or "kokkos").
[[nodiscard]] constexpr std::string_view mdspan_backend() noexcept {
  return rawdev::md::uses_std_mdspan ? "std" : "kokkos";
}

/// Non-owning, row-major 2D view on a single float image plane.
/// Index order is (row, column), i.e. view[y, x] (C++23 multidimensional subscript).
using ImageView = rawdev::md::mdspan<float, rawdev::md::dextents<std::size_t, 2>>;

/// Read-only variant of ImageView.
using ConstImageView = rawdev::md::mdspan<const float, rawdev::md::dextents<std::size_t, 2>>;

/// Wraps a contiguous buffer of height * width floats as a 2D view.
/// Throws std::invalid_argument if buffer.size() != height * width or the
/// product overflows std::size_t.
[[nodiscard]] ImageView make_view(std::span<float> buffer, std::size_t height, std::size_t width);

/// Writes value * (row + column) into every element; handy for tests.
void fill_gradient(ImageView view, float value) noexcept;

/// Sum of all elements of the view.
[[nodiscard]] double sum(ConstImageView view) noexcept;

}  // namespace rawdev::core
